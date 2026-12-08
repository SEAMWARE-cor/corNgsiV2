//
// FILE            v2Entities.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                    // bool
#include <stddef.h>                                     // NULL
#include <string.h>                                     // strcmp, strncmp

#include "corTree/CorNode.h"                            // CorNode, CorArray
#include "corRest/CorRestState.h"                       // corRest
#include "corNgsild/corNgsild.h"                        // corNgsild, ldStripSysAttrs, ldEntityToApi
#include "corNgsild/LdFormat.h"                         // LdFormatSimplified

#include "serviceRoutines/getEntities.h"                // getEntities
#include "serviceRoutines/getEntity.h"                  // getEntity

#include "v2EntityFromLd.h"                             // v2EntityFromLd
#include "v2Headers.h"                                  // v2TenantSet, v2ScopeSet, v2ScopeCheck
#include "v2Q.h"                                        // v2FeaturesCheck, v2QSet
#include "v2Geo.h"                                      // v2GeoSet
#include "v2Entities.h"                                 // Own interface



// -----------------------------------------------------------------------------
//
// optionsCountIs - is "count" one of the options (?options=count,keyValues)?
//
// NGSI-LD's options parser accepts count and does nothing with it - its count is ?count=true. NGSIv2's is an option.
//
static bool optionsCountIs(void)
{
  for (int ix = 0; ix < corRest.in.uriParamCount; ix++)
  {
    if (strcmp(corRest.in.uriParamV[ix].key, "options") != 0)
      continue;

    const char* tokenP = corRest.in.uriParamV[ix].value;

    while ((tokenP != NULL) && (*tokenP != 0))
    {
      if ((strncmp(tokenP, "count", 5) == 0) && ((tokenP[5] == 0) || (tokenP[5] == ',')))
        return true;

      tokenP = strchr(tokenP, ',');
      if (tokenP != NULL)
        ++tokenP;
    }
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// countHeaderRename - NGSILD-Results-Count is NGSIv2's Fiware-Total-Count
//
static void countHeaderRename(void)
{
  for (int ix = 0; ix < corRest.out.headerCount; ix++)
  {
    if (strcmp(corRest.out.headerV[ix].key, "NGSILD-Results-Count") == 0)
      corRest.out.headerV[ix].key = (char*) "Fiware-Total-Count";
  }
}



// -----------------------------------------------------------------------------
//
// responseToV2 - what the NGSI-LD routine answered (storage form), as NGSIv2
//
// The NGSI-LD render hook still runs after this: rawResponse keeps it from making the tree NGSI-LD's API form,
// and it compacts the names - and the type values - with the request's @context (the broker's default user
// context, --defaultUserContext, as an NGSIv2 request brings none): the same @context the migration expanded
// the NGSIv2 names with.
//
static void responseToV2(void)
{
  if (corRest.out.problemType != NULL)
    return;

  CorNode* treeP     = corRest.out.responseTree;
  bool     keyValues = (corNgsild.format == LdFormatSimplified);

  corNgsild.rawResponse = true;
  countHeaderRename();

  if (treeP == NULL)
    return;

  ldStripSysAttrs(treeP);

  if (treeP->type == CorArray)
  {
    for (CorNode* entityP = treeP->value.head; entityP != NULL; entityP = entityP->next)
    {
      ldEntityToApi(entityP, &corRest.kalloc);
      v2EntityFromLd(entityP, keyValues, corRest.kallocP);
    }
  }
  else
  {
    ldEntityToApi(treeP, &corRest.kalloc);
    v2EntityFromLd(treeP, keyValues, corRest.kallocP);
  }
}



// -----------------------------------------------------------------------------
//
// v2GetEntities - GET /v2/entities
//
// NGSI-LD's Query Entities. With the broker's --distributed, a query is forwarded to the Context Sources registered
// for it (NGSI-LD registrations), as an NGSI-LD query is: an NGSIv2 client gets NGSI-LD's federation. A query with
// no selector at all (type, attrs, q, a geo-query) is fine in NGSIv2 but too wide to forward (§ 10.4.3.4): it is
// answered from this broker's own entities.
//
// Fiware-Service is the tenant, Fiware-ServicePath the scope selection (scopeQ). A service with no tenant has no
// entities: an empty array.
//
bool v2GetEntities(void)
{
  if (optionsCountIs())
    corNgsild.count = true;

  if ((v2FeaturesCheck() == false) || (v2QSet() == false) || (v2GeoSet() == false) || (v2TenantSet(false) == false) || (v2ScopeSet() == false))
  {
    if ((corRest.out.problemType == NULL) && (corNgsild.count == true))
    {
      corRest.out.headerV[corRest.out.headerCount].key   = (char*) "Fiware-Total-Count";
      corRest.out.headerV[corRest.out.headerCount].value = (char*) "0";
      corRest.out.headerCount++;
    }

    return true;
  }

  bool selector = (corNgsild.typeV != NULL) || (corNgsild.typeExpr != NULL) || (corNgsild.attrsV != NULL) || (corNgsild.qExpr != NULL) || (corNgsild.georel != NULL);

  if (selector == false)
    corNgsild.local = true;

  getEntities();
  responseToV2();

  return true;
}



// -----------------------------------------------------------------------------
//
// v2GetEntity - GET /v2/entities/{entityId}
//
// Within the Fiware-Service (tenant) and Fiware-ServicePath (scope): an entity out of them is not found.
// With the broker's --distributed, NGSI-LD's Retrieve Entity is distributed: the Context Sources registered for the
// entity are asked too.
//
bool v2GetEntity(void)
{
  if ((v2FeaturesCheck() == false) || (v2TenantSet(true) == false) || (v2ScopeSet() == false))
    return true;

  getEntity();
  v2ScopeCheck();
  responseToV2();

  return true;
}
