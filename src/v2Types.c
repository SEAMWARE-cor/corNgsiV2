//
// FILE            v2Types.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// GET /v2/types and GET /v2/types/{type} - the entity types, each with its entity count and the attributes its
// entities have, each attribute with its NGSIv2 attribute types.
//
// An NGSIv2 attribute type is a value's: its valueType, or what its JSON value is (v2EntityFromLd.c) - so the types
// come from the entities themselves. NGSI-LD's Query Entities (getEntities, the service routine GET /v2/entities
// runs) reads them, a page of 1000 at a time, local, the Fiware-ServicePath its scope selection (v2ScopeSet); each
// entity made NGSIv2 as GET /v2/entities makes it, and aggregated: its type, its attributes, their types. Orion
// aggregates the same way, over every entity of the service path. options=values with no service path (or "/#") is
// the type names alone: NGSI-LD's Retrieve Available Entity Types (getTypes), the store's type aggregation - no
// entity read.
//
// Types, attributes and attribute types are compacted with the request's @context (the broker's default user context)
// and sorted by name; limit (default 20) and offset page the types, options=count gives their number in
// Fiware-Total-Count.
//
#include <stdbool.h>                                    // bool
#include <stddef.h>                                     // NULL
#include <stdio.h>                                      // snprintf
#include <stdlib.h>                                     // qsort
#include <string.h>                                     // strcmp, memcpy, memset

#include "corAlloc/corAllocLib.h"                       // corAlloc
#include "corTree/CorNode.h"                            // CorNode, CorArray, CorString
#include "corTree/corTreeBuilder.h"                     // corTreeArray, corTreeObject, corTreeString, corTreeInteger, corTreeChildAdd
#include "corTree/corTreeLookup.h"                      // corTreeLookup
#include "corJsonld/corLdCompact.h"                     // corLdCompact
#include "corJsonld/corLdExpand.h"                      // corLdExpand
#include "corJsonld/corLdInit.h"                        // corLdCoreContext
#include "corRest/CorRestState.h"                       // corRest
#include "corNgsild/corNgsild.h"                        // corNgsild, ldEntityToApi
#include "corNgsild/LdFormat.h"                         // LdFormatNormalized
#include "corNgsild/CorTerm.h"                          // CorTermId, CorTermType
#include "corNgsild/ldTermId.h"                         // ldTermId
#include "corNgsild/ldError.h"                          // ldError
#include "corNgsild/LdProblem.h"                        // LD_ERROR_*

#include "serviceRoutines/getEntities.h"                // getEntities
#include "serviceRoutines/getTypes.h"                   // getTypes

#include "v2Builtins.h"                                 // V2Projection
#include "v2EntityFromLd.h"                             // v2EntityFromLd
#include "v2Headers.h"                                  // v2TenantSet, v2ScopeSet, v2HeaderValue
#include "v2Q.h"                                        // v2FeaturesCheck
#include "v2Options.h"                                  // v2OptionIs
#include "v2Types.h"                                    // Own interface



// -----------------------------------------------------------------------------
//
// V2Names - a growing set of names, compacted
//
typedef struct V2Names
{
  const char** nameV;
  int          n;
  int          size;
} V2Names;



// -----------------------------------------------------------------------------
//
// V2Attr - one attribute of an entity type: its name and the NGSIv2 attribute types its values have
//
typedef struct V2Attr
{
  const char* name;
  V2Names     types;
} V2Attr;



// -----------------------------------------------------------------------------
//
// V2Type - one entity type: its name, its entity count, its attributes
//
typedef struct V2Type
{
  const char* name;
  int         count;
  V2Attr*     attrV;
  int         attrN;
  int         attrSize;
} V2Type;



// -----------------------------------------------------------------------------
//
// V2Types - the entity types the entities have
//
typedef struct V2Types
{
  V2Type* typeV;
  int     n;
  int     size;
} V2Types;



// -----------------------------------------------------------------------------
//
// growTo - an array of n items of itemSize grown, when full, to twice its size (at least 8); *sizeP its size
//
static void* growTo(void* arrayP, int n, int* sizeP, int itemSize)
{
  if (n < *sizeP)
    return arrayP;

  int   size  = (*sizeP == 0) ? 8 : *sizeP * 2;
  void* newP  = corAlloc(corRest.kallocP, size * itemSize);

  if (n > 0)
    memcpy(newP, arrayP, n * itemSize);

  *sizeP = size;
  return newP;
}



// -----------------------------------------------------------------------------
//
// nameAdd - a name to a set, unless it is in it
//
static void nameAdd(V2Names* namesP, const char* name)
{
  for (int ix = 0; ix < namesP->n; ix++)
  {
    if (strcmp(namesP->nameV[ix], name) == 0)
      return;
  }

  namesP->nameV = (const char**) growTo(namesP->nameV, namesP->n, &namesP->size, sizeof(char*));
  namesP->nameV[namesP->n++] = name;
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
// typeOf - the entity type of that name, added if not there yet
//
static V2Type* typeOf(V2Types* typesP, const char* name)
{
  for (int ix = 0; ix < typesP->n; ix++)
  {
    if (strcmp(typesP->typeV[ix].name, name) == 0)
      return &typesP->typeV[ix];
  }

  typesP->typeV = (V2Type*) growTo(typesP->typeV, typesP->n, &typesP->size, sizeof(V2Type));

  V2Type* typeP = &typesP->typeV[typesP->n++];

  memset(typeP, 0, sizeof(V2Type));
  typeP->name = name;

  return typeP;
}



// -----------------------------------------------------------------------------
//
// attrOf - the attribute of that name of an entity type, added if not there yet
//
static V2Attr* attrOf(V2Type* typeP, const char* name)
{
  for (int ix = 0; ix < typeP->attrN; ix++)
  {
    if (strcmp(typeP->attrV[ix].name, name) == 0)
      return &typeP->attrV[ix];
  }

  typeP->attrV = (V2Attr*) growTo(typeP->attrV, typeP->attrN, &typeP->attrSize, sizeof(V2Attr));

  V2Attr* attrP = &typeP->attrV[typeP->attrN++];

  memset(attrP, 0, sizeof(V2Attr));
  attrP->name = name;

  return attrP;
}



// -----------------------------------------------------------------------------
//
// entityAggregate - one entity (NGSIv2 normalized, names expanded) into the aggregation: its type counted, each of
// its attributes and the attribute's type
//
static void entityAggregate(V2Types* typesP, CorNode* entityP)
{
  CorNode* typeNodeP = corTreeLookup(entityP, "type");

  if ((typeNodeP == NULL) || (typeNodeP->type != CorString))
    return;

  V2Type* typeP = typeOf(typesP, shortName(typeNodeP->value.s));

  typeP->count++;

  for (CorNode* attrNodeP = entityP->value.head; attrNodeP != NULL; attrNodeP = attrNodeP->next)
  {
    int termId = ldTermId(attrNodeP);

    if ((termId == CorTermId) || (termId == CorTermType) || (attrNodeP->type != CorObject))
      continue;

    V2Attr*  attrP     = attrOf(typeP, shortName(attrNodeP->name));
    CorNode* attrTypeP = corTreeLookup(attrNodeP, "type");

    if ((attrTypeP != NULL) && (attrTypeP->type == CorString))
      nameAdd(&attrP->types, shortName(attrTypeP->value.s));
  }
}



// -----------------------------------------------------------------------------
//
// typesScan - the entity types of the tenant's local entities in the request's Fiware-ServicePath (of the type
// typeIri, NULL: every type), each with its count and attributes: NGSI-LD's Query Entities, a page of 1000 at a time.
// false: the response is set (an error)
//
// Every page a query of its own: local (no forwarding), no automatic EntityMap (a page is the offset's), no count. What
// a page sets in the response (its headers, its tree) is forgotten.
//
static bool typesScan(const char* typeIri, V2Types* typesP)
{
  int          headerCount = corRest.out.headerCount;
  int          pageSize    = 1000;
  V2Projection projection;

  memset(&projection, 0, sizeof(projection));
  memset(typesP, 0, sizeof(V2Types));

  if (typeIri != NULL)
  {
    char** typeV = (char**) corAlloc(corRest.kallocP, 2 * sizeof(char*));

    typeV[0] = (char*) typeIri;
    typeV[1] = NULL;
    corNgsild.typeV = typeV;
  }

  corNgsild.local            = true;
  corNgsild.entityMapAutoOff = true;
  corNgsild.count            = false;
  corNgsild.attrsV           = NULL;
  corNgsild.format           = LdFormatNormalized;
  corNgsild.limit            = pageSize;

  for (int offset = 0; ; offset += pageSize)
  {
    corNgsild.offset         = offset;
    corRest.out.responseTree = NULL;

    getEntities();

    corRest.out.headerCount = headerCount;

    if (corRest.out.problemType != NULL)
      return false;

    CorNode* pageP = corRest.out.responseTree;
    int      n     = 0;

    for (CorNode* entityP = ((pageP != NULL) && (pageP->type == CorArray)) ? pageP->value.head : NULL; entityP != NULL; entityP = entityP->next)
    {
      ldEntityToApi(entityP, &corRest.kalloc);
      v2EntityFromLd(entityP, false, &projection, corRest.kallocP);
      entityAggregate(typesP, entityP);
      ++n;
    }

    if (n < pageSize)
      break;
  }

  corRest.out.responseTree = NULL;

  return true;
}



// -----------------------------------------------------------------------------
//
// typeNamesGet - the tenant's entity type names (NGSI-LD's Retrieve Available Entity Types, local), compacted, in a
// V2Types with no counts. false: the response is set (an error)
//
static bool typeNamesGet(V2Types* typesP)
{
  memset(typesP, 0, sizeof(V2Types));

  corNgsild.local   = true;
  corNgsild.details = false;

  getTypes();

  if (corRest.out.problemType != NULL)
    return false;

  CorNode* listP = (corRest.out.responseTree != NULL) ? corTreeLookup(corRest.out.responseTree, "typeList") : NULL;

  for (CorNode* nameP = (listP != NULL) ? listP->value.head : NULL; nameP != NULL; nameP = nameP->next)
  {
    if (nameP->type == CorString)
      typeOf(typesP, nameP->value.s);
  }

  corRest.out.responseTree = NULL;

  return true;
}



// -----------------------------------------------------------------------------
//
// nameCompare, typeCompare, attrCompare - for qsort: by name
//
static int nameCompare(const void* a, const void* b)
{
  return strcmp(*(const char* const*) a, *(const char* const*) b);
}

static int typeCompare(const void* a, const void* b)
{
  return strcmp(((const V2Type*) a)->name, ((const V2Type*) b)->name);
}

static int attrCompare(const void* a, const void* b)
{
  return strcmp(((const V2Attr*) a)->name, ((const V2Attr*) b)->name);
}



// -----------------------------------------------------------------------------
//
// typeBody - { [type: T,] attrs: { <name>: { types: [ ... ] } ... }, count: N } of one entity type (options=noAttrDetail:
// no types); withName false: no type member (GET /v2/types/{type})
//
static CorNode* typeBody(V2Type* typeP, bool withName, bool attrDetail)
{
  CorNode* bodyP  = corTreeObject(corRest.kallocP, NULL);
  CorNode* attrsP = corTreeObject(corRest.kallocP, "attrs");

  if (withName == true)
    corTreeChildAdd(bodyP, corTreeString(corRest.kallocP, "type", typeP->name));

  qsort(typeP->attrV, typeP->attrN, sizeof(V2Attr), attrCompare);

  for (int ix = 0; ix < typeP->attrN; ix++)
  {
    V2Attr*  attrP  = &typeP->attrV[ix];
    CorNode* attrNP = corTreeObject(corRest.kallocP, attrP->name);
    CorNode* typesP = corTreeArray(corRest.kallocP, "types");

    if (attrDetail == true)
    {
      qsort(attrP->types.nameV, attrP->types.n, sizeof(char*), nameCompare);

      for (int jx = 0; jx < attrP->types.n; jx++)
        corTreeChildAdd(typesP, corTreeString(corRest.kallocP, NULL, attrP->types.nameV[jx]));
    }

    corTreeChildAdd(attrNP, typesP);
    corTreeChildAdd(attrsP, attrNP);
  }

  corTreeChildAdd(bodyP, attrsP);
  corTreeChildAdd(bodyP, corTreeInteger(corRest.kallocP, "count", typeP->count));

  return bodyP;
}



// -----------------------------------------------------------------------------
//
// requestCheck - the features, the tenant (false and the response an empty array for a service with no tenant) and the
// Fiware-ServicePath (the scope selection of the query); false: the response is set. *scopedP: a service path selects
//
static bool requestCheck(bool* scopedP)
{
  if ((v2FeaturesCheck() == false) || (v2TenantSet(false) == false) || (v2ScopeSet(false) == false))
    return false;

  const char* servicePath = v2HeaderValue("Fiware-ServicePath");

  *scopedP = (servicePath != NULL) && (servicePath[0] != 0) && (strcmp(servicePath, "/#") != 0);

  return true;
}



// -----------------------------------------------------------------------------
//
// v2GetTypes - GET /v2/types
//
// options=values: the type names; options=noAttrDetail: each type with its attribute names and its entity count;
// neither: the attribute types too.
//
bool v2GetTypes(void)
{
  bool    values     = v2OptionIs("values");
  bool    attrDetail = (values == false) && (v2OptionIs("noAttrDetail") == false);
  bool    scoped     = false;
  int     offset     = corNgsild.offset;                              // the request's, before a scan pages its queries
  int     limit      = (corNgsild.limit > 0) ? corNgsild.limit : 20;
  V2Types types;

  corNgsild.rawResponse = true;

  if (requestCheck(&scoped) == false)
    return true;

  bool ok = ((values == true) && (scoped == false)) ? typeNamesGet(&types) : typesScan(NULL, &types);

  if (ok == false)
    return true;

  qsort(types.typeV, types.n, sizeof(V2Type), typeCompare);

  if (v2OptionIs("count"))
  {
    char* countBuf = corAlloc(corRest.kallocP, 16);

    snprintf(countBuf, 16, "%d", types.n);
    corRest.out.headerV[corRest.out.headerCount].key   = (char*) "Fiware-Total-Count";
    corRest.out.headerV[corRest.out.headerCount].value = countBuf;
    corRest.out.headerCount++;
  }

  CorNode* arrayP = corTreeArray(corRest.kallocP, NULL);

  for (int ix = offset; (ix < types.n) && (ix < offset + limit); ix++)
  {
    if (values)
      corTreeChildAdd(arrayP, corTreeString(corRest.kallocP, NULL, types.typeV[ix].name));
    else
      corTreeChildAdd(arrayP, typeBody(&types.typeV[ix], true, attrDetail));
  }

  corRest.out.responseTree   = arrayP;
  corRest.out.httpStatusCode = 200;

  return true;
}



// -----------------------------------------------------------------------------
//
// v2GetType - GET /v2/types/{type}
//
// The type's attributes (options=noAttrDetail: without their types) and its entity count. A type no entity has (in the
// service path): 404.
//
bool v2GetType(void)
{
  const char* typeName   = corRest.in.wildcard[0];
  bool        attrDetail = (v2OptionIs("noAttrDetail") == false);
  bool        scoped     = false;
  V2Types     types;

  corNgsild.rawResponse = true;

  if (requestCheck(&scoped) == false)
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

  if (typesScan((typeIri != NULL) ? typeIri : typeName, &types) == false)
    return true;

  if (types.n == 0)
  {
    ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Entity type not found", "Entity type not found");
    return true;
  }

  corRest.out.responseTree   = typeBody(&types.typeV[0], false, attrDetail);
  corRest.out.httpStatusCode = 200;

  return true;
}
