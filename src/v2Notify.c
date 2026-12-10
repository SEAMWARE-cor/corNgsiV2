//
// FILE            v2Notify.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// A subscription's notifications in NGSIv2's formats - notification.format x-ngsiv2-<attrsFormat> - rendered for
// the broker (corNgsild's ldNotifyV2Hook, installed by apiRegister).
//
// An NGSIv2 subscription is an NGSI-LD Subscription: the broker matches it and builds the notification's entities
// (normalized, the names expanded) as for any other. Here they become what NGSIv2 notifies, in the attrsFormat of the
// format's name:
//
//   x-ngsiv2-normalized            { "subscriptionId", "data": [ entities as GET /v2/entities gives them ] }
//   x-ngsiv2-keyValues             the same, the entities as with options=keyValues
//   x-ngsiv2-values                the same, each entity the array of its attribute values (options=values), in
//                                  the order of notification.attributes
//   x-ngsiv2-simplifiedNormalized  one notification per entity: the entity alone (normalized)
//   x-ngsiv2-simplifiedKeyValues   one notification per entity: the entity alone (keyValues)
//
// The names are those GET /v2 gives: compacted with the broker's default user @context (--defaultUserContext),
// whatever jsonldContext the subscription has. Each notification carries the headers NGSIv2 notifies with:
// Ngsiv2-AttrsFormat, Fiware-Service (the tenant; none for the default tenant) and Fiware-ServicePath (the scope of
// the entities: "/" for one with no Scope; several, comma-separated).
//
#include <stdbool.h>                                    // bool
#include <stddef.h>                                     // NULL
#include <string.h>                                     // strcmp, strlen, memcpy

#include "corAlloc/CorAlloc.h"                          // CorAlloc
#include "corAlloc/corAlloc.h"                          // corAlloc
#include "corTree/CorNode.h"                            // CorNode, CorArray, CorString
#include "corTree/corTreeBuilder.h"                     // corTreeObject, corTreeString, corTreeChildAdd, corTreeChildRemove
#include "corTree/corTreeLookup.h"                      // corTreeLookup
#include "corJsonld/corLdCompactTree.h"                 // corLdCompactTree, corLdCompactTreeWith
#include "corJsonld/corLdDownload.h"                    // corLdContextFromUrl
#include "corNgsild/CorNgsild.h"                        // ldDefaultContextUrl
#include "corNgsild/LdFormat.h"                         // LdFormat*
#include "corNgsild/LdSubCache.h"                       // LdSubCacheItem
#include "corNgsild/ldTermId.h"                         // ldTermId, ldNodeRename
#include "corNgsild/ldTypes.h"                          // ldFormatToString
#include "corNgsild/ldNotifyV2.h"                       // LdNotifyBody

#include "v2EntityFromLd.h"                             // v2EntityFromLd, V2Projection
#include "v2Values.h"                                   // v2ValuesRows
#include "v2Notify.h"                                   // Own interface



// -----------------------------------------------------------------------------
//
// servicePathOf - an entity's Fiware-ServicePath: its Scope, "/" with none (the first of several Scopes)
//
static const char* servicePathOf(CorNode* entityP)
{
  for (CorNode* memberP = entityP->value.head; memberP != NULL; memberP = memberP->next)
  {
    if (ldTermId(memberP) != CorTermScope)
      continue;

    if (memberP->type == CorString)
      return memberP->value.s;

    if ((memberP->type == CorArray) && (memberP->value.head != NULL) && (memberP->value.head->type == CorString))
      return memberP->value.head->value.s;
  }

  return "/";
}



// -----------------------------------------------------------------------------
//
// servicePathAdd - one entity's service path to the comma-separated list of a notification's, once
//
static const char* servicePathAdd(const char* list, const char* servicePath, CorAlloc* allocP)
{
  if (list == NULL)
    return servicePath;

  int listLen = strlen(list);
  int spLen   = strlen(servicePath);

  //
  // Already in the list?
  //
  for (const char* p = list; p != NULL; )
  {
    const char* comma = strchr(p, ',');
    int         len   = (comma != NULL) ? (int) (comma - p) : (int) strlen(p);

    if ((len == spLen) && (strncmp(p, servicePath, len) == 0))
      return list;

    p = (comma != NULL) ? comma + 1 : NULL;
  }

  char* newList = corAlloc(allocP, listLen + 1 + spLen + 1);

  memcpy(newList, list, listLen);
  newList[listLen] = ',';
  memcpy(&newList[listLen + 1], servicePath, spLen + 1);

  return newList;
}



// -----------------------------------------------------------------------------
//
// headersSet - the headers of one NGSIv2 notification
//
static void headersSet(LdNotifyBody* bodyP, const char* attrsFormat, const char* tenant, const char* servicePath)
{
  bodyP->headerN = 0;

  bodyP->headerNameV[bodyP->headerN]  = "Ngsiv2-AttrsFormat";
  bodyP->headerValueV[bodyP->headerN] = attrsFormat;
  bodyP->headerN++;

  if ((tenant != NULL) && (tenant[0] != 0))
  {
    bodyP->headerNameV[bodyP->headerN]  = "Fiware-Service";
    bodyP->headerValueV[bodyP->headerN] = tenant;
    bodyP->headerN++;
  }

  bodyP->headerNameV[bodyP->headerN]  = "Fiware-ServicePath";
  bodyP->headerValueV[bodyP->headerN] = servicePath;
  bodyP->headerN++;
}



// -----------------------------------------------------------------------------
//
// v2NotifyRender -
//
int v2NotifyRender(LdSubCacheItem* itemP, CorNode* dataP, const char* tenant, LdNotifyBody** bodyVP, CorAlloc* allocP)
{
  LdFormat     format      = itemP->format;
  bool         simplified  = (format == LdFormatV2SimplifiedNormalized) || (format == LdFormatV2SimplifiedKeyValues);
  bool         keyValues   = (format == LdFormatV2KeyValues) || (format == LdFormatV2SimplifiedKeyValues) || (format == LdFormatV2Values);
  const char*  attrsFormat = &ldFormatToString(format)[sizeof("x-ngsiv2-") - 1];
  V2Projection projection  = { .mdAll = true };
  int          entities    = 0;

  //
  // The entities as GET /v2 gives them - the service path of each taken first: v2EntityFromLd drops the Scope
  //
  for (CorNode* entityP = dataP->value.head; entityP != NULL; entityP = entityP->next)
    ++entities;

  const char** servicePathV = (const char**) corAlloc(allocP, entities * sizeof(char*));   // one notification per entity
  const char*  servicePaths = NULL;                                          // one notification of them all
  int          ix           = 0;

  for (CorNode* entityP = dataP->value.head; entityP != NULL; entityP = entityP->next)
  {
    servicePathV[ix] = servicePathOf(entityP);
    servicePaths     = servicePathAdd(servicePaths, servicePathV[ix], allocP);

    v2EntityFromLd(entityP, keyValues, &projection, allocP);
    ++ix;
  }

  if (format == LdFormatV2Values)
    v2ValuesRows(dataP, itemP->notifAttrsV, false, allocP);

  //
  // The names compacted as GET /v2 compacts them: with the default user @context
  //
  CorLdContext* contextP = (ldDefaultContextUrl != NULL) ? corLdContextFromUrl(ldDefaultContextUrl, allocP) : NULL;

  if (contextP != NULL)
    corLdCompactTreeWith(dataP, contextP, allocP);
  else
    corLdCompactTree(dataP, allocP);

  //
  // One notification of them all: subscriptionId and data
  //
  if (simplified == false)
  {
    LdNotifyBody* bodyP          = (LdNotifyBody*) corAlloc(allocP, sizeof(LdNotifyBody));
    CorNode*      notificationP  = corTreeObject(allocP, NULL);

    corTreeChildAdd(notificationP, corTreeString(allocP, "subscriptionId", itemP->subId));
    corTreeChildAdd(notificationP, dataP);   // the broker's "data", taken out of its Notification

    bodyP->treeP = notificationP;
    headersSet(bodyP, attrsFormat, tenant, servicePaths);

    *bodyVP = bodyP;
    return 1;
  }

  //
  // One notification per entity: the entity alone
  //
  LdNotifyBody* bodyV   = (LdNotifyBody*) corAlloc(allocP, entities * sizeof(LdNotifyBody));
  CorNode*      entityP = dataP->value.head;

  ix = 0;
  while (entityP != NULL)
  {
    CorNode* nextP = entityP->next;

    corTreeChildRemove(dataP, entityP);

    bodyV[ix].treeP = entityP;
    headersSet(&bodyV[ix], attrsFormat, tenant, servicePathV[ix]);

    ++ix;
    entityP = nextP;
  }

  *bodyVP = bodyV;
  return ix;
}
