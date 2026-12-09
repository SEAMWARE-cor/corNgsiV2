//
// FILE            v2OrderBy.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                    // bool
#include <stddef.h>                                     // NULL
#include <string.h>                                     // strcmp, strncmp, strchr, strcpy, strlen

#include "corAlloc/corAllocLib.h"                       // corAlloc
#include "corJsonld/corLdExpand.h"                      // corLdExpand
#include "corRest/CorRestState.h"                       // corRest
#include "corNgsild/corNgsild.h"                        // corNgsild, ldOrderDistributed
#include "corNgsild/LdOrder.h"                          // LdOrderTerm, LdOrderAsc, LdOrderDesc
#include "corNgsild/ldError.h"                          // ldError
#include "corNgsild/LdProblem.h"                        // LD_ERROR_BAD_REQUEST_DATA

#include "v2OrderBy.h"                                  // Own interface



// -----------------------------------------------------------------------------
//
// orderError - the translation's 400
//
static bool orderError(const char* detail, const char* value)
{
  ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "orderBy: %s: '%s'", detail, value);
  return false;
}



// -----------------------------------------------------------------------------
//
// memberOf - the NGSI-LD entity member an NGSIv2 orderBy field orders by
//
// id and type are the entity's own; the builtin attributes dateCreated, dateModified and dateExpires are its
// createdAt, modifiedAt and expiresAt; any other name is an attribute, expanded with the request's @context.
//
static char* memberOf(char* name)
{
  if ((strcmp(name, "id") == 0) || (strcmp(name, "type") == 0))
    return name;

  if (strcmp(name, "dateCreated")  == 0)  return (char*) "createdAt";
  if (strcmp(name, "dateModified") == 0)  return (char*) "modifiedAt";
  if (strcmp(name, "dateExpires")  == 0)  return (char*) "expiresAt";

  char* longName = corLdExpand(corNgsild.contextP, name, corRest.kallocP, NULL, NULL);

  return (longName != NULL) ? longName : name;
}



// -----------------------------------------------------------------------------
//
// v2OrderBySet - NGSIv2's orderBy (kept as sent in corNgsild.orderBy by the param hook) as the query's NGSI-LD order
//
// A comma-separated list of fields, each ascending, or descending with a '!' before it: NGSI-LD's orderBy with
// ";desc". geo:distance orders by the distance from the reference point of the geo-query, which must be
// georel=near: NGSI-LD's "<geoproperty>;dist-asc" from orderFrom - the geo-query's GeoProperty, any of them ('*')
// when the request names none, as the geo-query itself.
//
// NGSI-LD orders only what this broker has (§ 10.4.3.4: orderBy needs local=true), unless the broker is started with
// --orderDistributed: an NGSIv2 query with orderBy is answered from the broker's own entities, as Orion's is.
//
// The terms are built here, expanded, after the pre-service hook that expands NGSI-LD's orderBy has run.
//
bool v2OrderBySet(void)
{
  const char* v2OrderBy = corNgsild.orderBy;

  if ((v2OrderBy == NULL) || (v2OrderBy[0] == 0))
    return true;

  int count = 1;

  for (const char* cP = v2OrderBy; *cP != 0; ++cP)
  {
    if (*cP == ',')
      ++count;
  }

  LdOrderTerm* termV = (LdOrderTerm*) corAlloc(corRest.kallocP, (count + 1) * sizeof(LdOrderTerm));
  char*        copy  = (char*) corAlloc(corRest.kallocP, strlen(v2OrderBy) + 1);
  char*        nameP = copy;
  int          ix    = 0;

  strcpy(copy, v2OrderBy);
  memset(termV, 0, (count + 1) * sizeof(LdOrderTerm));

  while (nameP != NULL)
  {
    char* endP = strchr(nameP, ',');

    if (endP != NULL)
      *endP++ = 0;

    LdOrderTerm* termP = &termV[ix++];

    termP->dir = LdOrderAsc;
    if (*nameP == '!')
    {
      termP->dir = LdOrderDesc;
      ++nameP;
    }

    if (*nameP == 0)
      return orderError("empty field", v2OrderBy);

    char* member;

    if (strcmp(nameP, "geo:distance") == 0)
    {
      if ((corNgsild.georel == NULL) || (strncmp(corNgsild.georel, "near", 4) != 0) || (corNgsild.coordinates == NULL))
        return orderError("geo:distance needs a geo-query with georel=near", v2OrderBy);

      termP->byDistance        = true;
      member                   = (corNgsild.geoproperty != NULL) ? corNgsild.geoproperty : (char*) "location";
      corNgsild.orderFrom      = corNgsild.coordinates;
      corNgsild.orderGeometry  = NULL;   // the near geo-query's geometry is a point
    }
    else
      member = memberOf(nameP);

    char** segV = (char**) corAlloc(corRest.kallocP, 2 * sizeof(char*));

    segV[0] = member;
    segV[1] = NULL;

    termP->attrName = member;
    termP->pathSegV = segV;
    termP->pathSegN = 1;

    nameP = endP;
  }

  corNgsild.orderByV     = termV;
  corNgsild.orderByCount = ix;

  if (ldOrderDistributed == false)
    corNgsild.local = true;

  return true;
}
