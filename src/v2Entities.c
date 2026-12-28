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
#include <string.h>                                     // strcmp, strncmp, strchr, strcspn

#include "corAlloc/corAllocLib.h"                       // corAlloc
#include "corTree/CorNode.h"                            // CorNode, CorArray
#include "corTree/corTreeBuilder.h"                     // corTreeChildRemove
#include "corTree/corTreeLookup.h"                      // corTreeLookup
#include "corJsonld/corLdExpand.h"                      // corLdExpand
#include "corRest/CorRestState.h"                       // corRest
#include "corNgsild/corNgsild.h"                        // corNgsild, ldStripSysAttrs, ldEntityToApi
#include "corNgsild/LdFormat.h"                         // LdFormatSimplified, LdFormatNormalized
#include "corNgsild/CorTerm.h"                          // CorTermId, CorTermType
#include "corNgsild/ldTermId.h"                         // ldTermId, ldNodeRename
#include "corNgsild/ldError.h"                          // ldError
#include "corNgsild/LdProblem.h"                        // LD_ERROR_*

#include "serviceRoutines/getEntities.h"                // getEntities
#include "serviceRoutines/getEntity.h"                  // getEntity

#include "v2Builtins.h"                                 // V2Projection, v2ProjectionGet, v2AttrsList
#include "v2EntityFromLd.h"                             // v2EntityFromLd
#include "v2Headers.h"                                  // v2TenantSet, v2ScopeSet, v2ScopeCheck
#include "v2Q.h"                                        // v2FeaturesCheck, v2QSet
#include "v2Geo.h"                                      // v2GeoSet
#include "v2OrderBy.h"                                  // v2OrderBySet
#include "v2Options.h"                                  // v2OptionIs
#include "v2Values.h"                                   // v2ValuesOf, v2ValuesRows
#include "v2Entities.h"                                 // Own interface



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
// V2Shape - what an NGSIv2 read route answers: entities (an array, or one), or an entity's attributes (no id, no type)
//
typedef enum V2Shape
{
  V2ShapeEntity,
  V2ShapeAttrs
} V2Shape;



// -----------------------------------------------------------------------------
//
// entityToV2 - one entity of what the NGSI-LD routine answered (storage form), as NGSIv2
//
static void entityToV2(CorNode* entityP, V2Shape shape, bool keyValues, V2Projection* projP)
{
  ldEntityToApi(entityP, &corRest.kalloc);
  v2EntityFromLd(entityP, keyValues, projP, corRest.kallocP);

  if (shape == V2ShapeAttrs)
  {
    CorNode* memberP = entityP->value.head;

    while (memberP != NULL)
    {
      CorNode* nextP  = memberP->next;
      int      termId = ldTermId(memberP);

      if ((termId == CorTermId) || (termId == CorTermType))
        corTreeChildRemove(entityP, memberP);

      memberP = nextP;
    }
  }
}



// -----------------------------------------------------------------------------
//
// responseToV2 - what the NGSI-LD routine answered (storage form), as NGSIv2
//
// keyValues, values and unique (options) are NGSIv2's three simplified representations; values and unique are built
// from keyValues (v2Values.c).
//
// The system timestamps (createdAt, modifiedAt; the broker gives them when a builtin attribute or metadata is asked
// for: sysAttrs) are NGSIv2's builtin attributes and metadata, shown only when asked for (v2Builtins.c).
//
// The NGSI-LD render hook still runs after this: rawResponse keeps it from making the tree NGSI-LD's API form,
// and it compacts the names - and the type values - with the request's @context (the broker's default user
// context, --defaultUserContext, as an NGSIv2 request brings none): the same @context the migration expanded
// the NGSIv2 names with.
//
static void responseToV2(V2Shape shape)
{
  if (corRest.out.problemType != NULL)
    return;

  CorNode* treeP     = corRest.out.responseTree;
  bool     unique    = v2OptionIs("unique");
  bool     values    = unique || v2OptionIs("values");
  bool     keyValues = (corNgsild.format == LdFormatSimplified);

  corNgsild.rawResponse = true;
  countHeaderRename();

  if (treeP == NULL)
    return;

  V2Projection projection;
  char**       attrsV = values ? v2AttrsList(corRest.kallocP) : NULL;

  v2ProjectionGet(&projection, corRest.kallocP);

  if (corRest.out.problemType != NULL)                    // a name in metadata that cannot be one
  {
    corRest.out.responseTree = NULL;
    return;
  }

  if (corNgsild.sysAttrs == false)
    ldStripSysAttrs(treeP);

  if (treeP->type == CorArray)
  {
    for (CorNode* entityP = treeP->value.head; entityP != NULL; entityP = entityP->next)
      entityToV2(entityP, shape, keyValues, &projection);

    if (values)
      v2ValuesRows(treeP, attrsV, unique, corRest.kallocP);
  }
  else
  {
    entityToV2(treeP, shape, keyValues, &projection);

    if (values)
      corRest.out.responseTree = v2ValuesOf(treeP, attrsV, unique, corRest.kallocP);
  }

  if (values)
    v2ValuesCompact(corRest.out.responseTree, corNgsild.contextP, corRest.kallocP);
}



// -----------------------------------------------------------------------------
//
// v2GetEntities - GET /v2/entities
//
// NGSI-LD's Query Entities. With the broker's --distributed, a query is forwarded to the Context Sources registered
// for it (NGSI-LD registrations), as an NGSI-LD query is: an NGSIv2 client gets NGSI-LD's federation. A query with
// no selector at all (type, q, a geo-query - NGSIv2's attrs only projects) is fine in NGSIv2 but too wide to forward
// (§ 10.4.3.4): it is answered from this broker's own entities, as is a query with orderBy (v2OrderBy.c).
//
// Fiware-Service is the tenant, Fiware-ServicePath the scope selection (scopeQ). A service with no tenant has no
// entities: an empty array.
//
bool v2GetEntities(void)
{
  if (v2OptionIs("count"))
    corNgsild.count = true;

  if ((v2FeaturesCheck() == false) || (v2QSet() == false) || (v2GeoSet() == false) || (v2OrderBySet() == false) || (v2TenantSet(false) == false) || (v2ScopeSet(false) == false))
  {
    if ((corRest.out.problemType == NULL) && (corNgsild.count == true))
      v2CountHeader(0);

    return true;
  }

  bool selector = (corNgsild.typeV != NULL) || (corNgsild.typeExpr != NULL) || (corNgsild.qExpr != NULL) || (corNgsild.georel != NULL);

  if (selector == false)
    corNgsild.local = true;

  getEntities();
  responseToV2(V2ShapeEntity);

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
  if ((v2FeaturesCheck() == false) || (v2TenantSet(true) == false) || (v2ScopeSet(true) == false))
    return true;

  getEntity();
  v2ScopeCheck();
  responseToV2(V2ShapeEntity);

  return true;
}



// -----------------------------------------------------------------------------
//
// v2GetEntityAttrs - GET /v2/entities/{entityId}/attrs
//
// Retrieve Entity, without id and type.
//
bool v2GetEntityAttrs(void)
{
  if ((v2FeaturesCheck() == false) || (v2TenantSet(true) == false) || (v2ScopeSet(true) == false))
    return true;

  getEntity();
  v2ScopeCheck();
  responseToV2(V2ShapeAttrs);

  return true;
}



// -----------------------------------------------------------------------------
//
// attrRetrieve - the attribute {attrName} of the entity {entityId}, NGSIv2's normalized form; NULL after the error
//
// Retrieve Entity, projected on the one attribute (the name expanded with the request's @context, as attrs is).
// An entity without that attribute is NGSIv2's 404 "The entity does not have such an attribute".
//
static CorNode* attrRetrieve(void)
{
  if ((v2FeaturesCheck() == false) || (v2TenantSet(true) == false) || (v2ScopeSet(true) == false))
    return NULL;

  char*  attrName = corLdExpand(corNgsild.contextP, corRest.in.wildcard[1], corRest.kallocP, NULL, NULL);
  char** attrsV   = (char**) corAlloc(corRest.kallocP, 2 * sizeof(char*));

  attrsV[0] = (attrName != NULL) ? attrName : corRest.in.wildcard[1];
  attrsV[1] = NULL;

  corNgsild.attrsV = attrsV;
  corNgsild.format = LdFormatNormalized;

  getEntity();
  v2ScopeCheck();
  responseToV2(V2ShapeAttrs);

  if ((corRest.out.problemType != NULL) || (corRest.out.responseTree == NULL))
    return NULL;

  CorNode* attrP = corTreeLookup(corRest.out.responseTree, attrsV[0]);

  if (attrP == NULL)
  {
    corRest.out.responseTree = NULL;
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Not Found", "The entity does not have such an attribute");
    return NULL;
  }

  corTreeChildRemove(corRest.out.responseTree, attrP);
  ldNodeRename(attrP, NULL);
  corRest.out.responseTree = NULL;  // the routine answers the attribute, its value, or an error

  return attrP;
}



// -----------------------------------------------------------------------------
//
// v2GetEntityAttr - GET /v2/entities/{entityId}/attrs/{attrName}
//
bool v2GetEntityAttr(void)
{
  CorNode* attrP = attrRetrieve();

  if (attrP != NULL)
    corRest.out.responseTree = attrP;

  return true;
}



// -----------------------------------------------------------------------------
//
// acceptFirst - the first media range of the Accept header that is one of the given (NULL-terminated), its index;
// -1: none. No Accept header is */*. Parameters (;q=...) are not looked at: NGSIv2 takes the first that fits.
//
static int acceptFirst(const char** mediaV)
{
  const char* acceptP = (corRest.in.accept != NULL) ? corRest.in.accept : "*/*";

  while (*acceptP != 0)
  {
    while ((*acceptP == ' ') || (*acceptP == ','))
      ++acceptP;

    int len = strcspn(acceptP, ",; ");

    for (int ix = 0; mediaV[ix] != NULL; ix++)
    {
      if ((len == (int) strlen(mediaV[ix])) && (strncmp(acceptP, mediaV[ix], len) == 0))
        return ix;
    }

    acceptP = strchr(acceptP, ',');
    if (acceptP == NULL)
      break;
  }

  return -1;
}



// -----------------------------------------------------------------------------
//
// v2GetEntityAttrValue - GET /v2/entities/{entityId}/attrs/{attrName}/value
//
// The attribute's value. The service negotiates the media type itself (ownAccept), as NGSIv2 has it:
// - an object or an array: application/json or text/plain - the first of them the Accept header has (*/* is JSON);
//   with neither, 406
// - a string, number, boolean or null: text/plain (a string in quotes), when the Accept header has it; else 406
//
bool v2GetEntityAttrValue(void)
{
  CorNode* attrP = attrRetrieve();

  if (attrP == NULL)
    return true;

  CorNode* valueP = corTreeLookup(attrP, "value");

  if ((valueP->type == CorObject) || (valueP->type == CorArray))
  {
    static const char* jsonOrText[] = { "application/json", "application/*", "*/*", "text/plain", "text/*", NULL };
    int                ix           = acceptFirst(jsonOrText);

    if (ix == -1)
    {
      ldError(406, LD_ERROR_INVALID_REQUEST, "Not Acceptable", "accepted MIME types: application/json, text/plain");
      return true;
    }

    if (ix >= 3)
      corRest.out.contentType = (char*) "text/plain";
  }
  else
  {
    static const char* text[] = { "text/plain", "text/*", "*/*", NULL };

    if (acceptFirst(text) == -1)
    {
      ldError(406, LD_ERROR_INVALID_REQUEST, "Not Acceptable", "accepted MIME types: text/plain");
      return true;
    }

    corRest.out.contentType = (char*) "text/plain";
  }

  ldNodeRename(valueP, NULL);
  corRest.out.responseTree = valueP;

  return true;
}
