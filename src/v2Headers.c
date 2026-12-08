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
#include <strings.h>                                    // strcasecmp

#include "corTree/CorNode.h"                            // CorNode
#include "corTree/corTreeBuilder.h"                     // corTreeArray
#include "corTree/corTreeLookup.h"                      // corTreeLookup
#include "corRest/CorRestState.h"                       // corRest
#include "corNgsild/corNgsild.h"                        // corNgsild
#include "corNgsild/LdScopeExpr.h"                      // ldScopeExprParse
#include "corNgsild/ldEntityMatch.h"                    // ldEntityMatchScope
#include "corNgsild/ldError.h"                          // ldError
#include "corNgsild/LdProblem.h"                        // LD_ERROR_*

#include "db/Tenant.h"                                  // Tenant, tenantLookup

#include "v2Headers.h"                                  // Own interface



// -----------------------------------------------------------------------------
//
// headerValue - the value of a request header, NULL if the request has none
//
static const char* headerValue(const char* name)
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
// The routes only read, so a tenant is never created here.
//
bool v2TenantSet(bool retrieve)
{
  const char* service = headerValue("Fiware-Service");

  if ((service == NULL) || (service[0] == 0))
    return true;

  const char* ldTenant = headerValue("NGSILD-Tenant");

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
// v2ScopeSet -
//
bool v2ScopeSet(void)
{
  const char* servicePath = headerValue("Fiware-ServicePath");

  if ((servicePath == NULL) || (servicePath[0] == 0))
    return true;

  corNgsild.scopeQ    = (char*) servicePath;
  corNgsild.scopeExpr = ldScopeExprParse(servicePath, corRest.kallocP);

  return (corNgsild.scopeExpr != NULL);
}



// -----------------------------------------------------------------------------
//
// v2ScopeCheck -
//
void v2ScopeCheck(void)
{
  if ((corNgsild.scopeExpr == NULL) || (corRest.out.problemType != NULL) || (corRest.out.responseTree == NULL))
    return;

  if (ldEntityMatchScope(corTreeLookup(corRest.out.responseTree, "scope"), corNgsild.scopeExpr) == true)
    return;

  corRest.out.responseTree = NULL;
  ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Entity not found", "entity '%s' not found", corRest.in.wildcard[0]);
}
