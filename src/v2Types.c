//
// FILE            v2Types.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// GET /v2/types and GET /v2/types/{type} - the entity types, each with its entity count and the attributes its
// entities have.
//
// Both come from the store's type aggregation (db.typeList, as NGSI-LD's GET /types/{type}): one call, the types,
// their counts and their attribute names, without a single entity built. What it does not have:
//
// - the attribute types (NGSIv2's "types" of each attribute): an NGSIv2 attribute type is a value's valueType, or
//   what its JSON value is (v2EntityFromLd.c) - per value, and the aggregation knows the NGSI-LD attribute types
//   only. Until the stores aggregate them, a request without options=noAttrDetail is a 501.
// - the Fiware-ServicePath scope: the aggregation counts the tenant's entities. A request in a scope (any service
//   path but none or "/#") is a 501 until then too.
//
// The local entities only, as NGSIv2 query with no selector (v2Entities.c). Types and attributes are compacted with
// the request's @context (the broker's default user context) and sorted by name; limit (default 20) and offset page
// the types, options=count gives their number in Fiware-Total-Count.
//
#include <stdbool.h>                                    // bool
#include <stddef.h>                                     // NULL
#include <stdio.h>                                      // snprintf
#include <stdlib.h>                                     // qsort
#include <string.h>                                     // strcmp

#include "corAlloc/corAllocLib.h"                       // corAlloc
#include "corTree/CorNode.h"                            // CorNode, CorArray, CorString
#include "corTree/corTreeBuilder.h"                     // corTreeArray, corTreeObject, corTreeString, corTreeInteger, corTreeChildAdd
#include "corTree/corTreeLookup.h"                      // corTreeLookup
#include "corJsonld/corLdCompact.h"                     // corLdCompact
#include "corJsonld/corLdExpand.h"                      // corLdExpand
#include "corJsonld/corLdInit.h"                        // corLdCoreContext
#include "corRest/CorRestState.h"                       // corRest
#include "corNgsild/corNgsild.h"                        // corNgsild
#include "corNgsild/ldError.h"                          // ldError
#include "corNgsild/LdProblem.h"                        // LD_ERROR_*

#include "db/DbDriver.h"                                // db, DB_OK
#include "db/Tenant.h"                                  // Tenant

#include "v2Headers.h"                                  // v2TenantSet, v2HeaderValue
#include "v2Q.h"                                        // v2FeaturesCheck
#include "v2Options.h"                                  // v2OptionIs
#include "v2Types.h"                                    // Own interface



// -----------------------------------------------------------------------------
//
// V2Type - one entity type of the aggregation, its name compacted
//
typedef struct V2Type
{
  const char* name;
  CorNode*    rowP;    // { typeIri, entityCount, attrs: [ IRI ... ] }
} V2Type;



// -----------------------------------------------------------------------------
//
// nameCompare - for qsort: types and attributes by name
//
static int nameCompare(const void* a, const void* b)
{
  return strcmp(((const V2Type*) a)->name, ((const V2Type*) b)->name);
}



// -----------------------------------------------------------------------------
//
// shortName - an IRI compacted with the request's @context; the IRI itself when nothing compacts it
//
static const char* shortName(const char* iri)
{
  CorLdContext* ctxP    = (corNgsild.contextP != NULL) ? corNgsild.contextP : corLdCoreContext();
  const char*   compact = corLdCompact(ctxP, iri, &corRest.kalloc);

  return (compact != NULL) ? compact : iri;
}



// -----------------------------------------------------------------------------
//
// notYet - a 501 for what needs the attribute types or the scope in the aggregation
//
static bool notYet(const char* description)
{
  ldError(501, LD_ERROR_OP_NOT_SUPPORTED, "Not Implemented", "%s", description);
  return false;
}



// -----------------------------------------------------------------------------
//
// typesGet - the tenant's entity types, sorted by name, in *typesP; *nP of them. false: the response is set (an error,
// or, for a service with no tenant, an empty array)
//
static bool typesGet(bool values, V2Type** typesP, int* nP)
{
  *nP = 0;

  if ((v2FeaturesCheck() == false) || (v2TenantSet(false) == false))
    return false;

  const char* servicePath = v2HeaderValue("Fiware-ServicePath");

  if ((servicePath != NULL) && (servicePath[0] != 0) && (strcmp(servicePath, "/#") != 0))
    return notYet("entity types within a Fiware-ServicePath are not implemented yet (only none or /#)");

  if ((values == false) && (v2OptionIs("noAttrDetail") == false))
    return notYet("the attribute types are not implemented yet - options=noAttrDetail gives the attribute names");

  if (db.typeList == NULL)
  {
    ldError(422, LD_ERROR_OP_NOT_SUPPORTED, "Not supported by the database", "this database cannot list entity types");
    return false;
  }

  CorNode* listP = NULL;

  if ((db.typeList((Tenant*) corNgsild.tenantP, true, &listP) != DB_OK) || (listP == NULL))
  {
    ldError(500, LD_ERROR_INTERNAL_ERROR, "Internal Error", "the database could not list the entity types");
    return false;
  }

  int n = 0;
  for (CorNode* rowP = listP->value.head; rowP != NULL; rowP = rowP->next)
    ++n;

  V2Type* typeV = (V2Type*) corAlloc(corRest.kallocP, (n + 1) * sizeof(V2Type));
  n = 0;

  for (CorNode* rowP = listP->value.head; rowP != NULL; rowP = rowP->next)
  {
    CorNode* iriP = corTreeLookup(rowP, "typeIri");

    if ((iriP == NULL) || (iriP->type != CorString))
      continue;

    typeV[n].name = shortName(iriP->value.s);
    typeV[n].rowP = rowP;
    ++n;
  }

  qsort(typeV, n, sizeof(V2Type), nameCompare);

  *typesP = typeV;
  *nP     = n;

  return true;
}



// -----------------------------------------------------------------------------
//
// typeBody - { [type: T,] attrs: { <name>: { types: [] } ... }, count: N } of one entity type (options=noAttrDetail: no
// types); typeName NULL: no type member (GET /v2/types/{type})
//
static CorNode* typeBody(CorNode* rowP, const char* typeName)
{
  CorNode* bodyP   = corTreeObject(corRest.kallocP, NULL);
  CorNode* attrsP  = corTreeObject(corRest.kallocP, "attrs");
  CorNode* namesP  = corTreeLookup(rowP, "attrs");
  CorNode* countP  = corTreeLookup(rowP, "entityCount");

  if (typeName != NULL)
    corTreeChildAdd(bodyP, corTreeString(corRest.kallocP, "type", typeName));

  if ((namesP != NULL) && (namesP->type == CorArray))
  {
    int n = 0;
    for (CorNode* nameP = namesP->value.head; nameP != NULL; nameP = nameP->next)
      ++n;

    V2Type* attrV = (V2Type*) corAlloc(corRest.kallocP, (n + 1) * sizeof(V2Type));
    n = 0;

    for (CorNode* nameP = namesP->value.head; nameP != NULL; nameP = nameP->next)
    {
      if (nameP->type != CorString)
        continue;

      attrV[n].name = shortName(nameP->value.s);
      attrV[n].rowP = NULL;
      ++n;
    }

    qsort(attrV, n, sizeof(V2Type), nameCompare);

    for (int ix = 0; ix < n; ix++)
    {
      CorNode* attrP = corTreeObject(corRest.kallocP, attrV[ix].name);

      corTreeChildAdd(attrP, corTreeArray(corRest.kallocP, "types"));
      corTreeChildAdd(attrsP, attrP);
    }
  }

  corTreeChildAdd(bodyP, attrsP);
  corTreeChildAdd(bodyP, corTreeInteger(corRest.kallocP, "count", ((countP != NULL) && (countP->type == CorInt)) ? countP->value.i : 0));

  return bodyP;
}



// -----------------------------------------------------------------------------
//
// v2GetTypes - GET /v2/types
//
// options=values: the type names; options=noAttrDetail: each type with its attribute names and its entity count.
//
bool v2GetTypes(void)
{
  bool    values = v2OptionIs("values");
  V2Type* typeV  = NULL;
  int     n      = 0;

  corNgsild.rawResponse = true;

  if (typesGet(values, &typeV, &n) == false)
    return true;

  if (v2OptionIs("count"))
  {
    char* countBuf = corAlloc(corRest.kallocP, 16);

    snprintf(countBuf, 16, "%d", n);
    corRest.out.headerV[corRest.out.headerCount].key   = (char*) "Fiware-Total-Count";
    corRest.out.headerV[corRest.out.headerCount].value = countBuf;
    corRest.out.headerCount++;
  }

  int      offset = corNgsild.offset;
  int      limit  = (corNgsild.limit > 0) ? corNgsild.limit : 20;
  CorNode* arrayP = corTreeArray(corRest.kallocP, NULL);

  for (int ix = offset; (ix < n) && (ix < offset + limit); ix++)
  {
    if (values)
      corTreeChildAdd(arrayP, corTreeString(corRest.kallocP, NULL, typeV[ix].name));
    else
      corTreeChildAdd(arrayP, typeBody(typeV[ix].rowP, typeV[ix].name));
  }

  corRest.out.responseTree   = arrayP;
  corRest.out.httpStatusCode = 200;

  return true;
}



// -----------------------------------------------------------------------------
//
// v2GetType - GET /v2/types/{type}
//
// options=noAttrDetail: the type's attribute names and its entity count. A type no entity has: 404.
//
bool v2GetType(void)
{
  const char* typeName = corRest.in.wildcard[0];
  V2Type*     typeV    = NULL;
  int         n        = 0;

  corNgsild.rawResponse = true;

  if (typesGet(false, &typeV, &n) == false)
  {
    if ((corRest.out.problemType == NULL) && (corRest.out.responseTree != NULL))  // no tenant: no entities, no type
    {
      corRest.out.responseTree = NULL;
      ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Entity type not found", "Entity type not found");
    }

    return true;
  }

  CorLdContext* ctxP    = (corNgsild.contextP != NULL) ? corNgsild.contextP : corLdCoreContext();
  const char*   typeIri = corLdExpand(ctxP, typeName, &corRest.kalloc, NULL, NULL);

  for (int ix = 0; ix < n; ix++)
  {
    CorNode* iriP = corTreeLookup(typeV[ix].rowP, "typeIri");

    if ((typeIri != NULL) && (strcmp(iriP->value.s, typeIri) == 0))
    {
      corRest.out.responseTree   = typeBody(typeV[ix].rowP, NULL);
      corRest.out.httpStatusCode = 200;
      return true;
    }
  }

  ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Entity type not found", "Entity type not found");
  return true;
}
