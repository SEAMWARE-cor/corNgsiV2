//
// FILE            v2OpQuery.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// POST /v2/op/query - NGSIv2's query with its filters in the payload:
//
//   {
//     "entities":   [ { "id" | "idPattern", "type" } ... ],
//     "attrs":      [ "temperature", ... ],
//     "expression": { "q", "mq", "georel", "geometry", "coords" },
//     "metadata":   [ "accuracy", ... ]
//   }
//
// with limit, offset, orderBy and options in the URL. It answers as GET /v2/entities does, and is that query: attrs,
// metadata and the members of expression are its URL parameters of the same names, and the entities are NGSI-LD's
// EntitySelectors (TS 104-175 § 5.2.6.6.3) - an entity is returned when one of them matches it, as NGSI-LD's
// POST /entityOperations/query has them (ldQueryBodyToParams): its id (or idPattern) and its type; with no type, any
// type.
//
// An element of entities has an id or an idPattern, one of them (the NGSIv2 specification); typePattern is a 400, as
// an NGSI-LD query has no regular expression for types (a subscription has: x-ngsiv2-typePattern).
//
#include <stdbool.h>                                    // bool
#include <stddef.h>                                     // NULL
#include <stdint.h>                                     // uint64_t
#include <string.h>                                     // strcmp, strlen, memcpy

#include "corAlloc/corAllocLib.h"                       // corAlloc
#include "corTree/CorNode.h"                            // CorNode, CorObject, CorArray, CorString
#include "corTree/corTreeBuilder.h"                     // corTreeObject, corTreeArray, corTreeString, corTreeChildAdd
#include "corTree/corTreeLookup.h"                      // corTreeLookup
#include "corRest/CorRestState.h"                       // corRest
#include "corNgsild/ldError.h"                          // ldError
#include "corNgsild/LdProblem.h"                        // LD_ERROR_BAD_REQUEST_DATA
#include "corNgsild/ldCheckUri.h"                       // ldCheckUri
#include "corNgsild/ldQueryBody.h"                      // ldQueryBodyToParams
#include "corNgsild/ldParams.h"                         // LD_PARAM_GEOREL, LD_PARAM_GEOMETRY

#include "v2Entities.h"                                 // v2GetEntities
#include "v2Q.h"                                        // v2ParamHook
#include "v2OpQuery.h"                                  // Own interface



// -----------------------------------------------------------------------------
//
// badRequest - the 400 of a payload member
//
static bool badRequest(const char* member, const char* detail)
{
  ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "%s: %s", member, detail);
  return false;
}



// -----------------------------------------------------------------------------
//
// bodyParam - a payload member as the URL parameter of the same name: in the request's URL parameters (the
// projection reads attrs and metadata there, as GET /v2/entities has them), with its bit of the given parameters
// when it is an NGSI-LD parameter (the geo-query's completeness is checked on them) - 0: none - and through the
// query's parameter hook
//
static void bodyParam(const char* name, const char* value, uint64_t ldParamBit)
{
  int              n      = corRest.in.uriParamCount;
  CorRestKeyValue* paramV = (CorRestKeyValue*) corAlloc(corRest.kallocP, (n + 1) * sizeof(CorRestKeyValue));

  if (n > 0)
    memcpy(paramV, corRest.in.uriParamV, n * sizeof(CorRestKeyValue));

  paramV[n].key   = (char*) name;
  paramV[n].value = (char*) value;

  corRest.in.uriParamV     = paramV;
  corRest.in.uriParamCount = n + 1;
  corRest.in.uriParamMask |= ldParamBit;

  v2ParamHook(name, value);
}



// -----------------------------------------------------------------------------
//
// stringList - an array of strings (attrs, metadata) as a comma-separated list; NULL: the 400 is set
//
static const char* stringList(CorNode* arrayP)
{
  if (arrayP->type != CorArray)
  {
    badRequest(arrayP->name, "not an array of strings");
    return NULL;
  }

  int len = 1;

  for (CorNode* itemP = arrayP->value.head; itemP != NULL; itemP = itemP->next)
  {
    if ((itemP->type != CorString) || (itemP->value.s[0] == 0) || (strchr(itemP->value.s, ',') != NULL))
    {
      badRequest(arrayP->name, "each item a name");
      return NULL;
    }

    len += strlen(itemP->value.s) + 1;
  }

  char* list = (char*) corAlloc(corRest.kallocP, len);
  int   ix   = 0;

  for (CorNode* itemP = arrayP->value.head; itemP != NULL; itemP = itemP->next)
  {
    int itemLen = strlen(itemP->value.s);

    if (ix > 0)
      list[ix++] = ',';

    memcpy(&list[ix], itemP->value.s, itemLen);
    ix += itemLen;
  }

  list[ix] = 0;
  return list;
}



// -----------------------------------------------------------------------------
//
// selectorAdd - one element of entities as an NGSI-LD EntitySelector, added to selectorsP; false: the 400 is set
//
static bool selectorAdd(CorNode* elemP, CorNode* selectorsP)
{
  if (elemP->type != CorObject)
    return badRequest("entities", "each item an object");

  CorNode* selP = corTreeObject(corRest.kallocP, NULL);
  CorNode* idP  = NULL;
  CorNode* patP = NULL;
  CorNode* typeP = NULL;

  for (CorNode* memberP = elemP->value.head; memberP != NULL; memberP = memberP->next)
  {
    if ((memberP->type != CorString) || (memberP->value.s[0] == 0))
      return badRequest("entities", "id, idPattern and type are strings, not empty");

    if (strcmp(memberP->name, "id") == 0)
      idP = memberP;
    else if (strcmp(memberP->name, "idPattern") == 0)
      patP = memberP;
    else if (strcmp(memberP->name, "type") == 0)
      typeP = memberP;
    else if (strcmp(memberP->name, "typePattern") == 0)
      return badRequest("entities", "typePattern is not supported - an entity type is an NGSI-LD type, no pattern selects it");
    else
      return badRequest("entities", "an item has id or idPattern, and type");
  }

  if ((idP == NULL) && (patP == NULL))
    return badRequest("entities", "an item has id or idPattern");

  if ((idP != NULL) && (patP != NULL))
    return badRequest("entities", "an item has id or idPattern, not both");

  if ((idP != NULL) && (ldCheckUri(idP->value.s) == false))   // the 400 is set
    return false;

  if (idP != NULL)
    corTreeChildAdd(selP, corTreeString(corRest.kallocP, "id", idP->value.s));
  else
    corTreeChildAdd(selP, corTreeString(corRest.kallocP, "idPattern", patP->value.s));

  corTreeChildAdd(selP, corTreeString(corRest.kallocP, "type", (typeP != NULL) ? typeP->value.s : "*"));
  corTreeChildAdd(selectorsP, selP);

  return true;
}



// -----------------------------------------------------------------------------
//
// expressionSet - the members of expression as the URL parameters of the same names; false: the 400 is set
//
static bool expressionSet(CorNode* exprP)
{
  int geoMembers = 0;

  if (exprP->type != CorObject)
    return badRequest("expression", "not an object");

  for (CorNode* memberP = exprP->value.head; memberP != NULL; memberP = memberP->next)
  {
    const char* name = memberP->name;

    if ((strcmp(name, "q") != 0) && (strcmp(name, "mq") != 0) && (strcmp(name, "georel") != 0) && (strcmp(name, "geometry") != 0) && (strcmp(name, "coords") != 0))
      return badRequest("expression", "its members are q, mq, georel, geometry and coords");

    if ((memberP->type != CorString) || (memberP->value.s[0] == 0))
      return badRequest("expression", "q, mq, georel, geometry and coords are strings, not empty");

    if ((name[0] == 'g') || (name[0] == 'c'))              // georel, geometry, coords
      ++geoMembers;

    uint64_t bit = (strcmp(name, "georel") == 0) ? LD_PARAM_GEOREL : (strcmp(name, "geometry") == 0) ? LD_PARAM_GEOMETRY : 0;

    bodyParam(name, memberP->value.s, bit);
  }

  if ((geoMembers != 0) && (geoMembers != 3))
    return badRequest("expression", "a geo-query needs georel, geometry and coords");

  return true;
}



// -----------------------------------------------------------------------------
//
// v2PostQuery - POST /v2/op/query
//
bool v2PostQuery(void)
{
  CorNode* bodyP = corRest.in.requestTree;

  if ((bodyP == NULL) || (bodyP->type != CorObject))
  {
    badRequest("payload", "not a JSON object");
    return true;
  }

  CorNode* queryP     = corTreeObject(corRest.kallocP, NULL);     // NGSI-LD's Query: its EntitySelectors
  CorNode* selectorsP = corTreeArray(corRest.kallocP, "entities");

  corTreeChildAdd(queryP, corTreeString(corRest.kallocP, "type", "Query"));

  for (CorNode* memberP = bodyP->value.head; memberP != NULL; memberP = memberP->next)
  {
    if (strcmp(memberP->name, "entities") == 0)
    {
      if (memberP->type != CorArray)
      {
        badRequest("entities", "not an array");
        return true;
      }

      for (CorNode* elemP = memberP->value.head; elemP != NULL; elemP = elemP->next)
      {
        if (selectorAdd(elemP, selectorsP) == false)
          return true;
      }
    }
    else if ((strcmp(memberP->name, "attrs") == 0) || (strcmp(memberP->name, "metadata") == 0))
    {
      const char* list = stringList(memberP);

      if (list == NULL)
        return true;

      bodyParam(memberP->name, list, 0);
    }
    else if (strcmp(memberP->name, "expression") == 0)
    {
      if (expressionSet(memberP) == false)
        return true;
    }
    else
    {
      badRequest(memberP->name, "unknown - the payload's members are entities, attrs, expression and metadata");
      return true;
    }

    if (corRest.out.problemType != NULL)       // a parameter refused by its hook
      return true;
  }

  if (selectorsP->value.head != NULL)
    corTreeChildAdd(queryP, selectorsP);

  //
  // The EntitySelectors, and the names of the parameters above expanded (as the broker does a URL's before the
  // service runs)
  //
  if (ldQueryBodyToParams(queryP) == false)
    return true;

  return v2GetEntities();
}
