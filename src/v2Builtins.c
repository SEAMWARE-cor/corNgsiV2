//
// FILE            v2Builtins.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                    // bool
#include <stddef.h>                                     // NULL
#include <string.h>                                     // strcmp, strncmp, strlen, memcpy, strchr, strcpy

#include "corAlloc/corAllocLib.h"                       // corAlloc
#include "corJsonld/corLdExpand.h"                      // corLdExpand
#include "corRest/CorRestState.h"                       // corRest
#include "corNgsild/corNgsild.h"                        // corNgsild, ldParamHook

#include "v2Options.h"                                  // v2ParamListHas
#include "v2Builtins.h"                                 // Own interface



// -----------------------------------------------------------------------------
//
// builtinAttr - the NGSI-LD entity member of an NGSIv2 builtin attribute; NULL: not a builtin attribute
//
static const char* builtinAttr(const char* name, int len)
{
  if ((len == 11) && (strncmp(name, "dateCreated",  11) == 0))  return "createdAt";
  if ((len == 12) && (strncmp(name, "dateModified", 12) == 0))  return "modifiedAt";
  if ((len == 11) && (strncmp(name, "dateExpires",  11) == 0))  return "expiresAt";
  if ((len == 11) && (strncmp(name, "servicePath",  11) == 0))  return "scope";

  return NULL;
}



// -----------------------------------------------------------------------------
//
// v2AttrsHook - NGSIv2's attrs (from the param hook): a projection, NGSI-LD's pick
//
// NGSI-LD's attrs on a query selects too: only the entities with one of the attributes. NGSIv2's only projects - an
// entity without any of them is given with its id and type - and that is NGSI-LD's pick: "id,type,<attrs>".
// A builtin attribute is the entity member it shows (dateCreated: createdAt, ..., servicePath: scope); the times the
// broker gives with sysAttrs. '*' is every attribute: no pick (the builtin attributes beside it are taken from the entity as it comes).
//
void v2AttrsHook(const char* value)
{
  int   len   = strlen(value);
  char* pick  = (char*) corAlloc(corRest.kallocP, len + sizeof(",createdAt,modifiedAt,expiresAt") + sizeof("id,type"));
  int   ix    = sizeof("id,type") - 1;
  bool  all   = false;

  memcpy(pick, "id,type", ix);

  const char* tokenP = value;

  while (*tokenP != 0)
  {
    const char* endP     = strchr(tokenP, ',');
    int         tokenLen = (endP != NULL) ? (int) (endP - tokenP) : (int) strlen(tokenP);
    const char* member   = builtinAttr(tokenP, tokenLen);

    if (member != NULL)
    {
      if (member[0] != 's')                                    // the times: sysAttrs; the Scope is always there
        corNgsild.sysAttrs = true;
      tokenP   = member;
      tokenLen = strlen(member);
    }
    else if ((tokenLen == 1) && (*tokenP == '*'))
      all = true;

    if (tokenLen > 0)
    {
      pick[ix++] = ',';
      memcpy(&pick[ix], tokenP, tokenLen);
      ix += tokenLen;
    }

    if (endP == NULL)
      break;

    tokenP = endP + 1;
  }

  pick[ix] = 0;

  if (all == false)
    ldParamHook("pick", pick);
}



// -----------------------------------------------------------------------------
//
// v2MetadataHook - NGSIv2's metadata (from the param hook): a builtin metadata needs the broker's sysAttrs
//
// The metadata themselves are chosen in v2EntityFromLd (V2Projection), as NGSI-LD has no such parameter.
//
void v2MetadataHook(const char* value)
{
  const char* tokenP = value;

  while (*tokenP != 0)
  {
    const char* endP     = strchr(tokenP, ',');
    int         tokenLen = (endP != NULL) ? (int) (endP - tokenP) : (int) strlen(tokenP);

    if (((tokenLen == 11) && (strncmp(tokenP, "dateCreated", 11) == 0)) || ((tokenLen == 12) && (strncmp(tokenP, "dateModified", 12) == 0)))
      corNgsild.sysAttrs = true;

    if (endP == NULL)
      break;

    tokenP = endP + 1;
  }
}



// -----------------------------------------------------------------------------
//
// paramValue - the value of the URL parameter; NULL: the request has none
//
static const char* paramValue(const char* param)
{
  for (int ix = 0; ix < corRest.in.uriParamCount; ix++)
  {
    if (strcmp(corRest.in.uriParamV[ix].key, param) == 0)
      return corRest.in.uriParamV[ix].value;
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// listSplit - a comma-separated list as a NULL-terminated array of its names; each name twice when expanded is true:
// as sent and expanded with the request's @context (the names of the tree are expanded, but not the core terms')
//
static char** listSplit(const char* value, bool expanded, CorAlloc* allocP)
{
  int count = 1;

  for (const char* cP = value; *cP != 0; ++cP)
  {
    if (*cP == ',')
      ++count;
  }

  char** nameV = (char**) corAlloc(allocP, (2 * count + 1) * sizeof(char*));
  int    ix    = 0;
  char*  copy  = (char*) corAlloc(allocP, strlen(value) + 1);

  strcpy(copy, value);

  char* nameP = copy;

  while (nameP != NULL)
  {
    char* endP = strchr(nameP, ',');

    if (endP != NULL)
      *endP++ = 0;

    if (*nameP != 0)
    {
      nameV[ix++] = nameP;

      if (expanded)
      {
        char* longName = corLdExpand(corNgsild.contextP, nameP, allocP, NULL, NULL);

        if ((longName != NULL) && (strcmp(longName, nameP) != 0))
          nameV[ix++] = longName;
      }
    }

    nameP = endP;
  }

  nameV[ix] = NULL;

  return nameV;
}



// -----------------------------------------------------------------------------
//
// v2ProjectionGet - the request's V2Projection
//
void v2ProjectionGet(V2Projection* projP, CorAlloc* allocP)
{
  const char* metadata = paramValue("metadata");

  projP->dateCreated    = v2ParamListHas("attrs", "dateCreated");
  projP->dateModified   = v2ParamListHas("attrs", "dateModified");
  projP->dateExpires    = v2ParamListHas("attrs", "dateExpires");
  projP->servicePath    = v2ParamListHas("attrs", "servicePath");
  projP->alterationType = false;
  projP->mdDateCreated  = v2ParamListHas("metadata", "dateCreated");
  projP->mdDateModified = v2ParamListHas("metadata", "dateModified");
  projP->mdAll          = (metadata == NULL) || v2ParamListHas("metadata", "*");
  projP->mdV            = (projP->mdAll == false) ? listSplit(metadata, true, allocP) : NULL;
}



// -----------------------------------------------------------------------------
//
// v2AttrsList - the attributes of attrs, in its order, as an entity's member names are when v2Values.c reads them
//
// A user attribute's name expanded with the request's @context, a builtin attribute's as NGSIv2 names it.
// NULL: no attrs, or '*' in it - the entity's attributes as they come.
//
char** v2AttrsList(CorAlloc* allocP)
{
  const char* attrs = paramValue("attrs");

  if ((attrs == NULL) || (v2ParamListHas("attrs", "*") == true))
    return NULL;

  char** nameV = listSplit(attrs, false, allocP);

  for (int ix = 0; nameV[ix] != NULL; ix++)
  {
    if (builtinAttr(nameV[ix], strlen(nameV[ix])) != NULL)
      continue;

    char* longName = corLdExpand(corNgsild.contextP, nameV[ix], allocP, NULL, NULL);

    if (longName != NULL)
      nameV[ix] = longName;
  }

  return nameV;
}
