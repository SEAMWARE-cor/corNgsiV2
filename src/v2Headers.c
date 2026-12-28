//
// FILE            v2Headers.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                    // bool
#include <stddef.h>                                     // NULL
#include <stdio.h>                                      // snprintf
#include <string.h>                                     // strcmp, strlen, memcpy, strchr
#include <strings.h>                                    // strcasecmp

#include "corTree/CorNode.h"                            // CorNode
#include "corTree/corTreeBuilder.h"                     // corTreeArray, corTreeString, corTreeChildAdd
#include "corTree/corTreeLookup.h"                      // corTreeLookup
#include "corAlloc/corAllocLib.h"                       // corAlloc
#include "corRest/CorRestState.h"                       // corRest
#include "corNgsild/corNgsild.h"                        // corNgsild
#include "corNgsild/LdScopeExpr.h"                      // ldScopeExprParse
#include "corNgsild/ldQParse.h"                         // ldQParse
#include "corNgsild/ldExpandParams.h"                   // ldExpandParamsQ
#include "corNgsild/ldEntityMatch.h"                    // ldEntityMatchScope
#include "corNgsild/ldError.h"                          // ldError
#include "corNgsild/LdProblem.h"                        // LD_ERROR_*

#include "db/Tenant.h"                                  // Tenant, tenantLookup, tenantGetOrCreate, tenantNameValid

#include "v2Q.h"                                        // v2QDefaultInstance
#include "v2Headers.h"                                  // Own interface



// -----------------------------------------------------------------------------
//
// v2HeaderValue - the value of a request header, NULL if the request has none
//
const char* v2HeaderValue(const char* name)
{
  for (int ix = 0; ix < corRest.in.httpHeaderCount; ix++)
  {
    if (strcasecmp(corRest.in.httpHeaderV[ix].key, name) == 0)
      return corRest.in.httpHeaderV[ix].value;
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// v2TenantSet -
//
// The broker's tenant hook has already run, on NGSILD-Tenant: with no such header, the request is on the default
// tenant. Fiware-Service names the tenant for an NGSIv2 client; both, naming different tenants, is a 400.
// A read never creates a tenant (a creation: v2TenantCreateSet).
//
bool v2TenantSet(bool retrieve)
{
  const char* service = v2HeaderValue("Fiware-Service");

  if ((service == NULL) || (service[0] == 0))
    return true;

  const char* ldTenant = v2HeaderValue("NGSILD-Tenant");

  if ((ldTenant != NULL) && (ldTenant[0] != 0) && (strcasecmp(ldTenant, service) != 0))
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "Fiware-Service '%s' and NGSILD-Tenant '%s' name different tenants", service, ldTenant);
    return false;
  }

  Tenant* tP = tenantLookup(service);

  if (tP == NULL)
  {
    if (retrieve)
    {
      ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Entity not found", "entity '%s' not found", corRest.in.wildcard[0]);
      return false;
    }

    corRest.out.responseTree = corTreeArray(corRest.kallocP, NULL);
    corRest.out.httpStatusCode = 200;
    return false;
  }

  corNgsild.tenantP    = tP;
  corNgsild.tenantName = tP->name;

  return true;
}



// -----------------------------------------------------------------------------
//
// v2TenantCreateSet -
//
// As v2TenantSet, for a creation: a tenant Fiware-Service names that does not exist is created, as NGSILD-Tenant's
// is by an NGSI-LD creation.
//
bool v2TenantCreateSet(void)
{
  const char* service = v2HeaderValue("Fiware-Service");

  if ((service == NULL) || (service[0] == 0))
    return true;

  const char* ldTenant = v2HeaderValue("NGSILD-Tenant");

  if ((ldTenant != NULL) && (ldTenant[0] != 0) && (strcasecmp(ldTenant, service) != 0))
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "Fiware-Service '%s' and NGSILD-Tenant '%s' name different tenants", service, ldTenant);
    return false;
  }

  char why[160];

  if (tenantNameValid(service, why, sizeof(why)) == false)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "Fiware-Service: %s", why);
    return false;
  }

  Tenant* tP = tenantLookup(service);

  if ((tP == NULL) && ((tP = tenantGetOrCreate(service)) == NULL))
  {
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "the database of tenant '%s' could not be set up (the broker's log says why)", service);
    return false;
  }

  corNgsild.tenantP    = tP;
  corNgsild.tenantName = tP->name;

  return true;
}



// -----------------------------------------------------------------------------
//
// v2ScopeCreateSet -
//
// The entity a creation creates is in the service path Fiware-ServicePath names: its Scope. NGSIv2's root, "/" (and
// no Fiware-ServicePath at all), is no Scope - the entity has none. A creation names one path, no '#' and no list.
//
bool v2ScopeCreateSet(CorNode* entityP)
{
  const char* servicePath = v2HeaderValue("Fiware-ServicePath");

  if ((servicePath == NULL) || (servicePath[0] == 0) || (strcmp(servicePath, "/") == 0))
    return true;

  if ((servicePath[0] != '/') || (strchr(servicePath, ',') != NULL) || (strchr(servicePath, '#') != NULL))
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "Fiware-ServicePath '%s': an update names one absolute service path, no '#'", servicePath);
    return false;
  }

  corTreeChildAdd(entityP, corTreeString(corRest.kallocP, "scope", servicePath));

  return true;
}



// -----------------------------------------------------------------------------
//
// v2ScopeSet -
//
// NGSIv2's root service path is no NGSI-LD Scope (a Scope has a level, § 5.2.7): an NGSIv2 entity on "/" is an
// NGSI-LD Entity with no Scope. So the two paths that name the root are NGSIv2's, not scopeQ's:
//
//   /     the entities with no Scope - the query's q gets "!scope", and'ed with the client's q
//   /#    every entity, Scope or not - no selection at all
//
// Every other path is a scopeQ.
//
// The URL parameter scopeQ is NGSI-LD's scope selection, as in NGSI-LD (its "/#" is every entity WITH a Scope);
// the param hook has parsed it. Fiware-ServicePath and scopeQ in one request: 400 - one scope selection.
//
bool v2ScopeSet(bool retrieve)
{
  const char* servicePath = v2HeaderValue("Fiware-ServicePath");

  if ((servicePath == NULL) || (servicePath[0] == 0))
    return true;

  if (corNgsild.scopeQ == servicePath)   // set already, for an earlier entity of the same request (/v2/op/update)
    return true;

  if (corNgsild.scopeQ != NULL)
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "Fiware-ServicePath and scopeQ: one scope selection per request");
    return false;
  }

  if (strcmp(servicePath, "/#") == 0)
    return true;

  if (strcmp(servicePath, "/") == 0)
  {
    if (retrieve == true)                 // v2ScopeCheck looks at the entity
      return true;

    char* q;

    if ((corNgsild.q == NULL) || (corNgsild.q[0] == 0))
      q = (char*) "!scope";
    else
    {
      int len = strlen(corNgsild.q);

      q = corAlloc(corRest.kallocP, len + sizeof("();!scope"));
      q[0] = '(';
      memcpy(&q[1], corNgsild.q, len);
      memcpy(&q[1 + len], ");!scope", sizeof(");!scope"));
    }

    corNgsild.q     = q;
    corNgsild.qExpr = ldQParse(q, corRest.kallocP);

    v2QDefaultInstance(corNgsild.qExpr);

    return (corNgsild.qExpr != NULL) && ldExpandParamsQ(corRest.kallocP);
  }

  corNgsild.scopeQ    = (char*) servicePath;
  corNgsild.scopeExpr = ldScopeExprParse(servicePath, corRest.kallocP);

  return (corNgsild.scopeExpr != NULL);
}



// -----------------------------------------------------------------------------
//
// v2ScopeMatch -
//
bool v2ScopeMatch(CorNode* entityP)
{
  const char* servicePath = v2HeaderValue("Fiware-ServicePath");
  CorNode*    scopeP      = corTreeLookup(entityP, "scope");

  if ((servicePath != NULL) && (strcmp(servicePath, "/") == 0))
    return (scopeP == NULL);

  return (corNgsild.scopeExpr == NULL) || (ldEntityMatchScope(scopeP, corNgsild.scopeExpr) == true);
}



// -----------------------------------------------------------------------------
//
// v2ScopeIn -
//
bool v2ScopeIn(CorNode* entityP)
{
  if (v2ScopeMatch(entityP) == true)
    return true;

  ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Entity not found", "entity '%s' not found", corRest.in.wildcard[0]);
  return false;
}



// -----------------------------------------------------------------------------
//
// v2ScopeCheck -
//
void v2ScopeCheck(void)
{
  if ((corRest.out.problemType != NULL) || (corRest.out.responseTree == NULL))
    return;

  if (v2ScopeIn(corRest.out.responseTree) == false)
    corRest.out.responseTree = NULL;
}



// -----------------------------------------------------------------------------
//
// v2CountHeader -
//
void v2CountHeader(int n)
{
  char* countBuf = corAlloc(corRest.kallocP, 16);

  snprintf(countBuf, 16, "%d", n);

  corRest.out.headerV[corRest.out.headerCount].key   = (char*) "Fiware-Total-Count";
  corRest.out.headerV[corRest.out.headerCount].value = countBuf;
  corRest.out.headerCount++;
}
