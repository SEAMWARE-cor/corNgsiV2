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
//                                  subscriptionId NGSIv2's: the id without its urn:ngsi-ld:Subscription: (v2SubIdOf)
//   x-ngsiv2-keyValues             the same, the entities as with options=keyValues
//   x-ngsiv2-values                the same, each entity the array of its attribute values (options=values), in
//                                  the order of notification.attributes
//   x-ngsiv2-simplifiedNormalized  one notification per entity: the entity alone (normalized)
//   x-ngsiv2-simplifiedKeyValues   one notification per entity: the entity alone (keyValues)
//
// With notification.x-ngsiv2-covered (NGSIv2's covered), each attribute of notification.attributes the entity has not
// is there, null (coveredAdd).
//
// notification.x-ngsiv2-metadata (NGSIv2's notification.metadata) chooses the metadata shown, as the URL parameter
// metadata does for GET /v2 (notifyProjection): without it every metadata but the builtin ones.
//
// The names are those GET /v2 gives: compacted with the broker's default user @context (--defaultUserContext),
// whatever jsonldContext the subscription has. Each notification carries the headers NGSIv2 notifies with:
// Ngsiv2-AttrsFormat, Fiware-Service (the tenant; none for the default tenant) and Fiware-ServicePath (the scope of
// the entities: "/" for one with no Scope; several, comma-separated).
//
#include <stdbool.h>                                    // bool
#include <stddef.h>                                     // NULL
#include <ctype.h>                                      // tolower
#include <string.h>                                     // strcmp, strncmp, strlen, memcpy, memset, strchr, strstr
#include <strings.h>                                    // strcasecmp

#include "corBase/corUriHasUserinfo.h"                  // corUriHasUserinfo
#include "corAlloc/CorAlloc.h"                          // CorAlloc
#include "corAlloc/corAlloc.h"                          // corAlloc
#include "corTree/CorNode.h"                            // CorNode, CorArray, CorString
#include "corTree/corTreeBuilder.h"                     // corTreeObject, corTreeString, corTreeChildAdd, corTreeChildRemove
#include "corTree/corTreeLookup.h"                      // corTreeLookup
#include "corTree/corTreeClone.h"                       // corTreeClone
#include "corTree/corTreeChildReplace.h"                // corTreeChildReplace
#include "corJson/corJsonRender.h"                      // corJsonFastRender
#include "corJson/corJsonRenderSize.h"                  // corJsonFastRenderSize
#include "corJsonld/corLdCompactTree.h"                 // corLdCompactTree, corLdCompactTreeWith
#include "corJsonld/corLdDownload.h"                    // corLdContextFromUrl
#include "corJsonld/corLdCompact.h"                     // corLdCompact
#include "corJsonld/corLdExpand.h"                      // corLdExpand
#include "corJsonld/corLdInit.h"                        // corLdCoreContext
#include "corNgsild/CorNgsild.h"                        // ldDefaultContextUrl
#include "corNgsild/ldEntityToApi.h"                    // ldEntityToApi
#include "corNgsild/LdFormat.h"                         // LdFormat*
#include "corNgsild/LdSubCache.h"                       // LdSubCacheItem
#include "corNgsild/ldTermId.h"                         // ldTermId, ldNodeRename
#include "corNgsild/ldTypes.h"                          // ldFormatToString
#include "corNgsild/ldNotifyEntityRead.h"                // ldNotifyEntityRead
#include "corNgsild/ldNotifyV2.h"                       // LdNotifyBody

#include "v2EntityFromLd.h"                             // v2EntityFromLd, V2Projection
#include "v2Values.h"                                   // v2ValuesRows, v2ValuesOf
#include "v2Jexl.h"                                     // v2JexlEval
#include "v2Notify.h"                                   // Own interface



// -----------------------------------------------------------------------------
//
// v2SubIdOf - the subscription id an NGSIv2 notification carries: NGSIv2's own, the NGSI-LD id without its
// "urn:ngsi-ld:Subscription:" (a subscription migrated from Orion is urn:ngsi-ld:Subscription:<its hex>, its receivers
// keep getting the hex). An id with no such prefix, or nothing after it, is given whole.
//
const char* v2SubIdOf(const char* subId)
{
  if ((strncmp(subId, "urn:ngsi-ld:Subscription:", sizeof("urn:ngsi-ld:Subscription:") - 1) == 0) && (subId[sizeof("urn:ngsi-ld:Subscription:") - 1] != 0))
    return &subId[sizeof("urn:ngsi-ld:Subscription:") - 1];

  return subId;
}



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
// bodyInit - a body with room for n headers, NGSIv2's own put first: Ngsiv2-AttrsFormat, Fiware-Service (not on the
//            default tenant), Fiware-ServicePath - to Kafka Fiware-Servicepath, as Orion writes it: the names of a
//            Kafka message's headers are case-sensitive
//
static void bodyInit(LdNotifyBody* bodyP, int n, const char* uri, const char* attrsFormat, const char* tenant, const char* servicePath, CorAlloc* allocP)
{
  memset(bodyP, 0, sizeof(LdNotifyBody));

  bodyP->headerNameV  = (const char**) corAlloc(allocP, (n + 3) * sizeof(char*));
  bodyP->headerValueV = (const char**) corAlloc(allocP, (n + 3) * sizeof(char*));

  bodyP->headerNameV[bodyP->headerN]  = "Ngsiv2-AttrsFormat";
  bodyP->headerValueV[bodyP->headerN] = attrsFormat;
  bodyP->headerN++;

  if ((tenant != NULL) && (tenant[0] != 0))
  {
    bodyP->headerNameV[bodyP->headerN]  = "Fiware-Service";
    bodyP->headerValueV[bodyP->headerN] = tenant;
    bodyP->headerN++;
  }

  bool kafka = (uri != NULL) && (strncmp(uri, "kafka://", sizeof("kafka://") - 1) == 0);

  bodyP->headerNameV[bodyP->headerN]  = (kafka == true) ? "Fiware-Servicepath" : "Fiware-ServicePath";
  bodyP->headerValueV[bodyP->headerN] = servicePath;
  bodyP->headerN++;
}



// -----------------------------------------------------------------------------
//
// headerSet - a header of a custom notification, over one of the same name (any case); an empty value: not sent
//
static void headerSet(LdNotifyBody* bodyP, const char* name, const char* value)
{
  for (int ix = 0; ix < bodyP->headerN; ix++)
  {
    if (strcasecmp(bodyP->headerNameV[ix], name) != 0)
      continue;

    if (value[0] != 0)
      bodyP->headerValueV[ix] = value;
    else
    {
      for (int jx = ix + 1; jx < bodyP->headerN; jx++)
      {
        bodyP->headerNameV[jx - 1]  = bodyP->headerNameV[jx];
        bodyP->headerValueV[jx - 1] = bodyP->headerValueV[jx];
      }
      bodyP->headerN--;
    }

    return;
  }

  if (value[0] == 0)
    return;

  bodyP->headerNameV[bodyP->headerN]  = name;
  bodyP->headerValueV[bodyP->headerN] = value;
  bodyP->headerN++;
}



// -----------------------------------------------------------------------------
//
// Macros - what a ${...} of a custom notification is replaced with, for one entity
//
typedef struct Macros
{
  CorNode*     entityP;       // the entity, NGSIv2 normalized, its names compacted - as it is, before the projections
  const char*  service;       // the tenant ("" on the default one)
  const char*  servicePath;
  CorAlloc*    allocP;
  CorNode*     evaluatedP;    // the ngsi template's attributes evaluated so far that the entity has not (name: value)
  CorNode*     metadataP;     // the JEXL context's 'metadata' (attribute: { metadata: value }), made when first named
  CorNode*     referencesP;   // the JEXL context's 'contextReferences' (referencesOf); NULL: the template has none
} Macros;



// -----------------------------------------------------------------------------
//
// macroLookup - the JEXL context: contextReferences (over an attribute of that name, as in Orion), id, type, service,
//               servicePath, authToken (none: ""), metadata, else an attribute's value (an evaluated ngsi template
//               attribute first); NULL for a name it has not
//
static CorNode* macroLookup(void* lookupCtx, const char* name)
{
  Macros* macrosP = (Macros*) lookupCtx;

  if ((macrosP->referencesP != NULL) && (strcmp(name, "contextReferences") == 0))
    return macrosP->referencesP;

  if (macrosP->evaluatedP != NULL)
  {
    CorNode* evaluatedP = corTreeLookup(macrosP->evaluatedP, name);
    if (evaluatedP != NULL)
      return evaluatedP;
  }

  if (strcmp(name, "service") == 0)
    return corTreeString(macrosP->allocP, NULL, macrosP->service);
  if (strcmp(name, "servicePath") == 0)
    return corTreeString(macrosP->allocP, NULL, macrosP->servicePath);
  if (strcmp(name, "authToken") == 0)
    return corTreeString(macrosP->allocP, NULL, "");

  if (strcmp(name, "metadata") == 0)
  {
    if (macrosP->metadataP == NULL)
    {
      macrosP->metadataP = corTreeObject(macrosP->allocP, NULL);

      for (CorNode* attrP = macrosP->entityP->value.head; attrP != NULL; attrP = attrP->next)
      {
        CorNode* mdP = (attrP->type == CorObject) ? corTreeLookup(attrP, "metadata") : NULL;

        if ((mdP == NULL) || (mdP->type != CorObject))
          continue;

        CorNode* valuesP = corTreeObject(macrosP->allocP, attrP->name);
        for (CorNode* oneP = mdP->value.head; oneP != NULL; oneP = oneP->next)
        {
          CorNode* valueP = (oneP->type == CorObject) ? corTreeLookup(oneP, "value") : NULL;
          CorNode* copyP  = (valueP != NULL) ? corTreeClone(macrosP->allocP, valueP) : corTreeNull(macrosP->allocP, NULL);

          ldNodeRename(copyP, oneP->name);
          corTreeChildAdd(valuesP, copyP);
        }
        corTreeChildAdd(macrosP->metadataP, valuesP);
      }
    }
    return macrosP->metadataP;
  }

  CorNode* memberP = corTreeLookup(macrosP->entityP, name);

  if (memberP == NULL)
    return NULL;

  if ((strcmp(name, "id") == 0) || (strcmp(name, "type") == 0))
    return memberP;

  return (memberP->type == CorObject) ? corTreeLookup(memberP, "value") : NULL;
}



// -----------------------------------------------------------------------------
//
// macroValue - the value of ${expression}: a name the context has (an attribute's, even one named temperature-basic),
//              else the JEXL expression's value (v2Jexl.c); NULL: undefined
//
static CorNode* macroValue(Macros* macrosP, const char* expr, int len)
{
  char nameBuf[256];

  if (len < (int) sizeof(nameBuf))
  {
    memcpy(nameBuf, expr, len);
    nameBuf[len] = 0;

    CorNode* valueP = macroLookup(macrosP, nameBuf);
    if (valueP != NULL)
      return valueP;
  }

  return v2JexlEval(expr, len, macroLookup, macrosP, macrosP->allocP);
}



// -----------------------------------------------------------------------------
//
// macroEnd - the '}' that ends the macro at p ("${"): braces counted (a JEXL object), quoted text skipped; NULL if none
//
static const char* macroEnd(const char* p)
{
  int depth = 0;

  for (p += 2; *p != 0; p++)
  {
    if ((*p == '\'') || (*p == '"'))
    {
      char quote = *p;

      for (++p; (*p != 0) && (*p != quote); p++)
      {
        if ((*p == '\\') && (p[1] != 0))
          ++p;
      }
      if (*p == 0)
        return NULL;
    }
    else if (*p == '{')
      ++depth;
    else if (*p == '}')
    {
      if (depth == 0)
        return p;
      --depth;
    }
  }

  return NULL;
}



// -----------------------------------------------------------------------------
//
// macroText - a text with each ${expression} replaced: a string as it is, any other value as JSON, nothing for an
//             undefined one (an attribute the entity has not)
//
static char* macroText(Macros* macrosP, const char* text)
{
  int   size = strlen(text) + 1;
  char* outP   = NULL;
  int   outLen = 0;

  //
  // The size first: each value rendered once more is cheap, and texts are short
  //
  for (int pass = 0; pass < 2; pass++)
  {
    const char* p = text;

    if (pass == 1)
      outP = corAlloc(macrosP->allocP, size);

    outLen = 0;
    while (*p != 0)
    {
      const char* end = ((p[0] == '$') && (p[1] == '{')) ? macroEnd(p) : NULL;

      if (end == NULL)
      {
        if (pass == 1)
          outP[outLen] = *p;
        ++outLen;
        ++p;
        continue;
      }

      CorNode*    valueP = macroValue(macrosP, &p[2], (int) (end - &p[2]));
      const char* str    = "";

      if ((valueP != NULL) && (valueP->type == CorString))
        str = valueP->value.s;
      else if (valueP != NULL)
      {
        char* json = corAlloc(macrosP->allocP, corJsonFastRenderSize(valueP) + 1);

        corJsonFastRender(valueP, json);
        str = json;
      }

      int len = strlen(str);

      if (pass == 0)
        size += len;
      else
        memcpy(&outP[outLen], str, len);

      outLen += len;
      p       = end + 1;
    }
  }

  outP[outLen] = 0;
  return outP;
}



// -----------------------------------------------------------------------------
//
// macroTree - a JSON template with its macros replaced, in place: a string that is one ${expression} and nothing else
//             becomes the value, as it is (a number stays a number; null for an undefined one); in any other string
//             each ${expression} is replaced as in a text
//
static void macroString(Macros* macrosP, CorNode* containerP, CorNode* nodeP);

static void macroTree(Macros* macrosP, CorNode* containerP)
{
  CorNode* nodeP = containerP->value.head;

  while (nodeP != NULL)
  {
    CorNode* nextP = nodeP->next;

    if ((nodeP->type == CorObject) || (nodeP->type == CorArray))
      macroTree(macrosP, nodeP);
    else if (nodeP->type == CorString)
      macroString(macrosP, containerP, nodeP);

    nodeP = nextP;
  }
}



// -----------------------------------------------------------------------------
//
// macroString - one string of a template, in its container: a ${expression} and nothing else replaced by the value,
//               else each ${expression} replaced as in a text
//
static void macroString(Macros* macrosP, CorNode* containerP, CorNode* nodeP)
{
  const char* s   = nodeP->value.s;
  int         len = strlen(s);

  if ((len > 3) && (s[0] == '$') && (s[1] == '{') && (macroEnd(s) == &s[len - 1]))
  {
    CorNode* valueP = macroValue(macrosP, &s[2], len - 3);
    CorNode* newP   = (valueP != NULL) ? corTreeClone(macrosP->allocP, valueP) : corTreeNull(macrosP->allocP, NULL);

    ldNodeRename(newP, nodeP->name);
    corTreeChildReplace(containerP, nodeP, newP);
  }
  else if (strstr(s, "${") != NULL)
    nodeP->value.s = macroText(macrosP, s);
}



// -----------------------------------------------------------------------------
//
// evalPriority - an ngsi template attribute's metadata evalPriority (1, first, to 100000), taken out; 100000 if none
//
static int evalPriority(CorNode* attrP)
{
  CorNode* mdP = (attrP->type == CorObject) ? corTreeLookup(attrP, "metadata") : NULL;
  CorNode* epP = ((mdP != NULL) && (mdP->type == CorObject)) ? corTreeLookup(mdP, "evalPriority") : NULL;
  CorNode* vP  = ((epP != NULL) && (epP->type == CorObject)) ? corTreeLookup(epP, "value") : NULL;

  if (epP != NULL)
    corTreeChildRemove(mdP, epP);   // a directive of the template, not a metadata of the notification

  if ((vP != NULL) && (vP->type == CorInt))
    return (int) vP->value.i;
  if ((vP != NULL) && (vP->type == CorFloat))
    return (int) vP->value.f;

  return 100000;
}



// -----------------------------------------------------------------------------
//
// ngsiEvaluate - an ngsi template's macros: its attributes in order of evalPriority (ties by name), the value of one
//                the entity has not then in the context of those after it (one it has keeps the entity's value there,
//                as Orion's documented examples give); id and type last
//
static void ngsiEvaluate(Macros* macrosP, CorNode* patchP)
{
  int n = 0;

  for (CorNode* p = patchP->value.head; p != NULL; p = p->next)
    ++n;

  CorNode** attrV = (CorNode**) corAlloc(macrosP->allocP, (n + 1) * sizeof(CorNode*));
  int*      prioV = (int*)      corAlloc(macrosP->allocP, (n + 1) * sizeof(int));
  int       attrs = 0;

  for (CorNode* p = patchP->value.head; p != NULL; p = p->next)
  {
    if ((strcmp(p->name, "id") == 0) || (strcmp(p->name, "type") == 0) || (p->type != CorObject))
      continue;

    int prio = evalPriority(p);
    int ix   = attrs++;

    while ((ix > 0) && ((prioV[ix - 1] > prio) || ((prioV[ix - 1] == prio) && (strcmp(attrV[ix - 1]->name, p->name) > 0))))
    {
      attrV[ix] = attrV[ix - 1];
      prioV[ix] = prioV[ix - 1];
      --ix;
    }
    attrV[ix] = p;
    prioV[ix] = prio;
  }

  for (int ix = 0; ix < attrs; ix++)
  {
    CorNode* attrP  = attrV[ix];
    macroTree(macrosP, attrP);

    if (corTreeLookup(attrP, "metadata") == NULL)   // normalized, as every attribute of the notification
      corTreeChildAdd(attrP, corTreeObject(macrosP->allocP, "metadata"));

    if (corTreeLookup(macrosP->entityP, attrP->name) != NULL)   // the entity's own value stays the context's
      continue;

    CorNode* valueP = corTreeLookup(attrP, "value");
    CorNode* copyP  = (valueP != NULL) ? corTreeClone(macrosP->allocP, valueP) : corTreeNull(macrosP->allocP, NULL);

    if (macrosP->evaluatedP == NULL)
      macrosP->evaluatedP = corTreeObject(macrosP->allocP, NULL);

    ldNodeRename(copyP, attrP->name);
    corTreeChildAdd(macrosP->evaluatedP, copyP);
  }

  CorNode* p = patchP->value.head;
  while (p != NULL)
  {
    CorNode* nextP = p->next;

    if ((p->type == CorString) && ((strcmp(p->name, "id") == 0) || (strcmp(p->name, "type") == 0)))
      macroString(macrosP, patchP, p);

    p = nextP;
  }
}



// -----------------------------------------------------------------------------
//
// urlEncodeAdd - a URL query component, percent-encoded, at the end of buf
//
static int urlEncodeAdd(char* buf, int at, const char* s)
{
  static const char hex[] = "0123456789ABCDEF";

  for (const unsigned char* p = (const unsigned char*) s; *p != 0; p++)
  {
    if (((*p >= 'a') && (*p <= 'z')) || ((*p >= 'A') && (*p <= 'Z')) || ((*p >= '0') && (*p <= '9')) || (strchr("-._~", *p) != NULL))
      buf[at++] = *p;
    else
    {
      buf[at++] = '%';
      buf[at++] = hex[*p >> 4];
      buf[at++] = hex[*p & 0xF];
    }
  }

  return at;
}



// -----------------------------------------------------------------------------
//
// urlWithQs - a custom notification's URL, its qs added (a parameter whose value is empty is left out)
//
static const char* urlWithQs(Macros* macrosP, const char* url, CorNode* qsP)
{
  int size = strlen(url) + 1;

  for (CorNode* paramP = qsP->value.head; paramP != NULL; paramP = paramP->next)
    size += 3 * (strlen(paramP->name) + strlen(macroText(macrosP, paramP->value.s))) + 2;

  char* buf = corAlloc(macrosP->allocP, size);
  int   at  = strlen(url);
  char  sep = (strchr(url, '?') != NULL) ? '&' : '?';

  memcpy(buf, url, at);

  for (CorNode* paramP = qsP->value.head; paramP != NULL; paramP = paramP->next)
  {
    const char* value = macroText(macrosP, paramP->value.s);

    if (value[0] == 0)
      continue;

    buf[at++] = sep;
    at        = urlEncodeAdd(buf, at, paramP->name);
    buf[at++] = '=';
    at        = urlEncodeAdd(buf, at, value);
    sep       = '&';
  }

  buf[at] = 0;
  return buf;
}



// -----------------------------------------------------------------------------
//
// keyValuesOf - an NGSIv2 normalized entity made keyValues, in place: each attribute its value
//
static void keyValuesOf(CorNode* entityP)
{
  CorNode* memberP = entityP->value.head;

  while (memberP != NULL)
  {
    CorNode* nextP  = memberP->next;
    CorNode* valueP = (memberP->type == CorObject) ? corTreeLookup(memberP, "value") : NULL;

    if (valueP != NULL)
    {
      corTreeChildRemove(memberP, valueP);
      ldNodeRename(valueP, memberP->name);
      corTreeChildReplace(entityP, memberP, valueP);
    }

    memberP = nextP;
  }
}



// -----------------------------------------------------------------------------
//
// ngsiPatch - a custom notification's ngsi (its macros replaced) over the entity: id and type replaced, its
//             attributes added or replaced
//
static void ngsiPatch(CorNode* entityP, CorNode* ngsiP)
{
  CorNode* memberP = ngsiP->value.head;

  while (memberP != NULL)
  {
    CorNode* nextP = memberP->next;
    CorNode* oldP  = corTreeLookup(entityP, memberP->name);

    corTreeChildRemove(ngsiP, memberP);

    if (oldP != NULL)
      corTreeChildReplace(entityP, oldP, memberP);
    else
      corTreeChildAdd(entityP, memberP);

    memberP = nextP;
  }
}



// -----------------------------------------------------------------------------
//
// payloadOf - a custom template's payload; NULL if it has none or it is "" (the default payload, as in Orion)
//
static CorNode* payloadOf(CorNode* hcP)
{
  CorNode* payloadP = corTreeLookup(hcP, "payload");

  if ((payloadP != NULL) && (payloadP->type == CorString) && (payloadP->value.s[0] == 0))
    return NULL;

  return payloadP;
}



// -----------------------------------------------------------------------------
//
// referencesOf - a custom template's contextReferences, for one entity notified: for each item, the entity its id and
//                type name (their macros replaced in the context of the entity notified, contextReferences not in it
//                yet), keyValues, its names compacted - null when there is none in the service path of the entity
//                notified, or a macro gives nothing. Each one read from the broker (ldNotifyEntityRead) - the tenant
//                of the notification
//
static CorNode* referencesOf(Macros* macrosP, CorNode* referencesTplP, CorLdContext* contextP)
{
  CorAlloc* allocP      = macrosP->allocP;
  CorNode*  referencesP = corTreeArray(allocP, NULL);

  for (CorNode* refP = referencesTplP->value.head; refP != NULL; refP = refP->next)
  {
    CorNode*    idP     = corTreeLookup(refP, "id");
    CorNode*    typeP   = corTreeLookup(refP, "type");
    const char* id      = macroText(macrosP, idP->value.s);
    const char* type    = macroText(macrosP, typeP->value.s);
    CorNode*    entityP = ((id[0] != 0) && (type[0] != 0)) ? ldNotifyEntityRead(id) : NULL;

    if ((entityP != NULL) && (strcmp(servicePathOf(entityP), macrosP->servicePath) != 0))
      entityP = NULL;

    if (entityP != NULL)
    {
      V2Projection projection;

      memset(&projection, 0, sizeof(projection));
      v2EntityFromLd(entityP, true, &projection, allocP);

      if (contextP != NULL)
        corLdCompactTreeWith(entityP, contextP, allocP);
      else
        corLdCompactTree(entityP, allocP);

      CorNode* entityTypeP = corTreeLookup(entityP, "type");

      if ((entityTypeP == NULL) || (entityTypeP->type != CorString) || (strcmp(entityTypeP->value.s, type) != 0))
        entityP = NULL;
    }

    if (entityP != NULL)
    {
      ldNodeRename(entityP, NULL);
      corTreeChildAdd(referencesP, entityP);
    }
    else
      corTreeChildAdd(referencesP, corTreeNull(allocP, NULL));
  }

  return referencesP;
}



// -----------------------------------------------------------------------------
//
// customRender - one custom notification (x-ngsiv2-httpCustom, -mqttCustom, -kafkaCustom), of one entity (NGSIv2 normalized,
//                compacted)
//
// payload: the text, text/plain (null: no body; "": as none); json: the JSON, application/json - the Ngsiv2-AttrsFormat of both
// "custom". Else the notification of the format (subscriptionId + data, the entity alone for a simplified one), the
// entity patched by ngsi when there is one. The headers of the template over NGSIv2's own (a Content-Type in them is
// the body's); qs added to the URL - the template's url, else the endpoint's uri; method and timeout. MQTT and Kafka: the topic
// rendered (Kafka: the key too), in the endpoint's uri. contextReferences: the entities its items name, in the macros' context.
//
static void customRender(LdNotifyBody* bodyP, LdSubCacheItem* itemP, CorNode* entityP, CorNode* macroEntityP, CorLdContext* contextP, const char* tenant, const char* servicePath, char** attrsV, CorAlloc* allocP)
{
  bool        kafka       = (itemP->v2KafkaCustom != NULL);
  CorNode*    hcP         = (kafka == true) ? itemP->v2KafkaCustom : (itemP->v2HttpCustom != NULL) ? itemP->v2HttpCustom : itemP->v2MqttCustom;
  CorNode*    topicP      = (itemP->v2HttpCustom == NULL) ? corTreeLookup(hcP, "topic") : NULL;     // MQTT, Kafka
  CorNode*    keyP        = (kafka == true) ? corTreeLookup(hcP, "key") : NULL;
  CorNode*    urlP        = corTreeLookup(hcP, "url");
  CorNode*    headersP    = corTreeLookup(hcP, "headers");
  CorNode*    qsP         = corTreeLookup(hcP, "qs");
  CorNode*    methodP     = corTreeLookup(hcP, "method");
  CorNode*    payloadP    = payloadOf(hcP);
  CorNode*    jsonP       = corTreeLookup(hcP, "json");
  CorNode*    ngsiP       = corTreeLookup(hcP, "ngsi");
  CorNode*    timeoutP    = corTreeLookup(hcP, "timeout");
  LdFormat    format      = itemP->format;
  const char* attrsFormat = ((payloadP != NULL) || (jsonP != NULL)) ? "custom" : &ldFormatToString(format)[sizeof("x-ngsiv2-") - 1];
  int         headers     = 0;
  Macros      macros      = { macroEntityP, (tenant != NULL) ? tenant : "", servicePath, allocP, NULL, NULL, NULL };
  CorNode*    refsTplP    = corTreeLookup(hcP, "contextReferences");

  if (refsTplP != NULL)
    macros.referencesP = referencesOf(&macros, refsTplP, contextP);

  if (headersP != NULL)
  {
    for (CorNode* hP = headersP->value.head; hP != NULL; hP = hP->next)
      ++headers;
  }

  bodyInit(bodyP, headers, itemP->endpointUri, attrsFormat, tenant, servicePath, allocP);

  //
  // The body
  //
  if (payloadP != NULL)
  {
    bodyP->contentType = "text/plain";

    if (payloadP->type == CorNull)
      bodyP->noBody = true;
    else
      bodyP->text = macroText(&macros, payloadP->value.s);
  }
  else if (jsonP != NULL)
  {
    CorNode* treeP = corTreeClone(allocP, jsonP);

    ldNodeRename(treeP, NULL);
    macroTree(&macros, treeP);
    bodyP->treeP = treeP;
  }
  else
  {
    if (ngsiP != NULL)
    {
      CorNode* patchP = corTreeClone(allocP, ngsiP);

      ngsiEvaluate(&macros, patchP);
      ngsiPatch(entityP, patchP);
    }

    bool     simplified = (format == LdFormatV2SimplifiedNormalized) || (format == LdFormatV2SimplifiedKeyValues);
    CorNode* itemTreeP  = entityP;

    if ((format == LdFormatV2KeyValues) || (format == LdFormatV2SimplifiedKeyValues) || (format == LdFormatV2Values))
      keyValuesOf(entityP);

    if (format == LdFormatV2Values)
      itemTreeP = v2ValuesOf(entityP, attrsV, false, allocP);

    if (simplified == true)
      bodyP->treeP = itemTreeP;
    else
    {
      CorNode* notificationP = corTreeObject(allocP, NULL);
      CorNode* dataP         = corTreeArray(allocP, "data");

      ldNodeRename(itemTreeP, NULL);
      corTreeChildAdd(dataP, itemTreeP);
      corTreeChildAdd(notificationP, corTreeString(allocP, "subscriptionId", v2SubIdOf(itemP->subId)));
      corTreeChildAdd(notificationP, dataP);
      bodyP->treeP = notificationP;
    }
  }

  //
  // The headers - a Content-Type is the body's
  //
  if (headersP != NULL)
  {
    for (CorNode* hP = headersP->value.head; hP != NULL; hP = hP->next)
    {
      const char* value = macroText(&macros, hP->value.s);

      if (kafka == true)                                       // names in lowercase, as Orion; Content-Type a header as any
      {
        int   len  = strlen(hP->name);
        char* name = corAlloc(allocP, len + 1);

        for (int ix = 0; ix <= len; ix++)
          name[ix] = tolower((unsigned char) hP->name[ix]);

        headerSet(bodyP, name, value);
      }
      else if (strcasecmp(hP->name, "Content-Type") == 0)
      {
        if (value[0] != 0)
          bodyP->contentType = value;
      }
      else
        headerSet(bodyP, hP->name, value);
    }
  }

  //
  // Where and how
  //
  if (keyP != NULL)
    bodyP->key = macroText(&macros, keyP->value.s);

  if (topicP != NULL)      // MQTT, Kafka: the endpoint's uri with the topic rendered - mqtt[s]://[user[:passwd]@]host[:port]/<topic>
  {
    const char* uri    = itemP->endpointUri;
    const char* hostP  = strstr(uri, "://");
    const char* slashP = (hostP != NULL) ? strchr(hostP + 3, '/') : NULL;
    int         len    = (slashP != NULL) ? (int) (slashP - uri) : (int) strlen(uri);
    const char* topic  = macroText(&macros, topicP->value.s);
    int         tLen   = strlen(topic);
    char*       mqttUrl = corAlloc(allocP, len + tLen + 2);

    memcpy(mqttUrl, uri, len);
    mqttUrl[len] = '/';
    memcpy(&mqttUrl[len + 1], topic, tLen + 1);

    bodyP->url = mqttUrl;
    return;
  }

  const char* url = (urlP != NULL) ? macroText(&macros, urlP->value.s) : itemP->endpointUri;

  bodyP->url       = (qsP != NULL) ? urlWithQs(&macros, url, qsP) : ((urlP != NULL) ? url : NULL);
  bodyP->method    = (methodP != NULL) ? methodP->value.s : NULL;
  bodyP->timeoutMs = (timeoutP != NULL) ? (int) timeoutP->value.i : 0;
}



// -----------------------------------------------------------------------------
//
// coveredAdd - x-ngsiv2-covered (NGSIv2's covered): each attribute of notification.attributes the entity has not, null -
//              keyValues: null; normalized: {"type": "None", "value": null, "metadata": {}}. The names are expanded here,
//              as attrsV's are
//
static void coveredAdd(CorNode* entityP, char** attrsV, bool keyValues, CorAlloc* allocP)
{
  for (int ix = 0; (attrsV != NULL) && (attrsV[ix] != NULL); ix++)
  {
    if (corTreeLookup(entityP, attrsV[ix]) != NULL)
      continue;

    if (keyValues)
      corTreeChildAdd(entityP, corTreeNull(allocP, attrsV[ix]));
    else
    {
      CorNode* attrP = corTreeObject(allocP, attrsV[ix]);

      corTreeChildAdd(attrP, corTreeString(allocP, "type", "None"));
      corTreeChildAdd(attrP, corTreeNull(allocP, "value"));
      corTreeChildAdd(attrP, corTreeObject(allocP, "metadata"));
      corTreeChildAdd(entityP, attrP);
    }
  }
}



// -----------------------------------------------------------------------------
//
// contextOf - a custom notification's macro context: the broker's x-ngsiv2-context (the whole entity, before the
//             notification's projections), taken off the entity and made NGSIv2 normalized, compacted, every metadata
//             (previousValue and actionType too, when the broker has them); NULL when the entity has none
//
static CorNode* contextOf(CorNode* entityP, CorLdContext* contextP, CorAlloc* allocP)
{
  CorNode* ctxP = corTreeLookup(entityP, "x-ngsiv2-context");

  if (ctxP == NULL)
    return NULL;

  corTreeChildRemove(entityP, ctxP);
  ldNodeRename(ctxP, NULL);

  V2Projection projection;

  memset(&projection, 0, sizeof(projection));
  projection.mdAll           = true;
  projection.mdPreviousValue = true;
  projection.mdActionType    = true;

  v2EntityFromLd(ctxP, false, &projection, allocP);

  if (contextP != NULL)
    corLdCompactTreeWith(ctxP, contextP, allocP);
  else
    corLdCompactTree(ctxP, allocP);

  return ctxP;
}



// -----------------------------------------------------------------------------
//
// notifyProjection - the metadata a notification shows: notification.x-ngsiv2-metadata, as the URL parameter
// metadata of GET /v2 - each name as given and expanded with the default user @context (the names of the entities
// are expanded), '*' every metadata, the builtin ones (dateCreated, dateModified, dateDeleted, previousValue,
// actionType) by name only. Without it: every metadata, no builtin one.
//
static void notifyProjection(LdSubCacheItem* itemP, CorLdContext* contextP, V2Projection* projP, CorAlloc* allocP)
{
  memset(projP, 0, sizeof(V2Projection));

  //
  // The builtin attributes notification.attributes names (expanded as the broker expanded them, with the
  // subscription's @context - an NGSIv2 subscription's is the default user @context)
  //
  for (int ix = 0; (itemP->notifAttrsV != NULL) && (itemP->notifAttrsV[ix] != NULL); ix++)
  {
    const char* name     = itemP->notifAttrsV[ix];
    CorLdContext* ctxP   = (contextP != NULL) ? contextP : corLdCoreContext();

    if      (strcmp(name, corLdExpand(ctxP, "dateCreated",    allocP, NULL, NULL)) == 0)  projP->dateCreated    = true;
    else if (strcmp(name, corLdExpand(ctxP, "dateModified",   allocP, NULL, NULL)) == 0)  projP->dateModified   = true;
    else if (strcmp(name, corLdExpand(ctxP, "dateExpires",    allocP, NULL, NULL)) == 0)  projP->dateExpires    = true;
    else if (strcmp(name, corLdExpand(ctxP, "servicePath",    allocP, NULL, NULL)) == 0)  projP->servicePath    = true;
    else if (strcmp(name, corLdExpand(ctxP, "alterationType", allocP, NULL, NULL)) == 0)  projP->alterationType = true;
    else if (strcmp(name, corLdExpand(ctxP, "dateDeleted",    allocP, NULL, NULL)) == 0)  projP->dateDeleted    = true;
  }

  if (itemP->v2MetadataV == NULL)
  {
    projP->mdAll = true;
    return;
  }

  int n = 0;

  while (itemP->v2MetadataV[n] != NULL)
    ++n;

  projP->mdV = (char**) corAlloc(allocP, (2 * n + 1) * sizeof(char*));

  int ix = 0;

  for (int jx = 0; jx < n; jx++)
  {
    char* name = itemP->v2MetadataV[jx];

    if      (strcmp(name, "*")             == 0)  projP->mdAll           = true;
    else if (strcmp(name, "dateCreated")   == 0)  projP->mdDateCreated   = true;
    else if (strcmp(name, "dateModified")  == 0)  projP->mdDateModified  = true;
    else if (strcmp(name, "dateDeleted")   == 0)  projP->mdDateDeleted   = true;
    else if (strcmp(name, "previousValue") == 0)  projP->mdPreviousValue = true;
    else if (strcmp(name, "actionType")    == 0)  projP->mdActionType    = true;
    else
    {
      char* longName = corLdExpand((contextP != NULL) ? contextP : corLdCoreContext(), name, allocP, NULL, NULL);

      projP->mdV[ix++] = name;
      if ((longName != NULL) && (strcmp(longName, name) != 0))
        projP->mdV[ix++] = longName;
    }
  }

  projP->mdV[ix] = NULL;
}



// -----------------------------------------------------------------------------
//
// v2NotifyRender -
//
int v2NotifyRender(LdSubCacheItem* itemP, CorNode* dataP, const char* tenant, LdNotifyBody** bodyVP, CorAlloc* allocP)
{
  LdFormat     format      = itemP->format;
  bool         custom      = (itemP->v2HttpCustom != NULL) || (itemP->v2MqttCustom != NULL) || (itemP->v2KafkaCustom != NULL);
  bool         simplified  = (format == LdFormatV2SimplifiedNormalized) || (format == LdFormatV2SimplifiedKeyValues);
  bool         keyValues   = (custom == false) && ((format == LdFormatV2KeyValues) || (format == LdFormatV2SimplifiedKeyValues) || (format == LdFormatV2Values));
  const char*  attrsFormat = &ldFormatToString(format)[sizeof("x-ngsiv2-") - 1];
  V2Projection projection;
  int          entities    = 0;

  //
  // The names compacted as GET /v2 compacts them: with the default user @context - and the metadata names asked for
  // expanded with it
  //
  CorLdContext* contextP = (ldDefaultContextUrl != NULL) ? corLdContextFromUrl(ldDefaultContextUrl, allocP) : NULL;

  notifyProjection(itemP, contextP, &projection, allocP);

  //
  // The entities as GET /v2 gives them - the service path of each taken first: v2EntityFromLd drops the Scope.
  // A custom notification's are normalized: its macros take the values from them.
  //
  for (CorNode* entityP = dataP->value.head; entityP != NULL; entityP = entityP->next)
    ++entities;

  const char** servicePathV = (const char**) corAlloc(allocP, entities * sizeof(char*));   // one notification per entity
  CorNode**    contextV     = (CorNode**) corAlloc(allocP, entities * sizeof(CorNode*));    // a custom one's macro context
  const char*  servicePaths = NULL;                                                         // one notification of them all
  int          ix           = 0;

  for (CorNode* entityP = dataP->value.head; entityP != NULL; entityP = entityP->next)
  {
    servicePathV[ix] = servicePathOf(entityP);
    servicePaths     = servicePathAdd(servicePaths, servicePathV[ix], allocP);
    contextV[ix]     = contextOf(entityP, contextP, allocP);

    v2EntityFromLd(entityP, keyValues, &projection, allocP);
    if (itemP->v2Covered && (format != LdFormatV2Values))   // values: an attribute of attrs it has not is null already
      coveredAdd(entityP, itemP->notifAttrsV, keyValues, allocP);
    ++ix;
  }

  if ((format == LdFormatV2Values) && (custom == false))
    v2ValuesRows(dataP, itemP->notifAttrsV, false, allocP);

  if (contextP != NULL)
    corLdCompactTreeWith(dataP, contextP, allocP);
  else
    corLdCompactTree(dataP, allocP);

  //
  // One notification of them all: subscriptionId and data
  //
  if ((simplified == false) && (custom == false))
  {
    LdNotifyBody* bodyP          = (LdNotifyBody*) corAlloc(allocP, sizeof(LdNotifyBody));
    CorNode*      notificationP  = corTreeObject(allocP, NULL);

    corTreeChildAdd(notificationP, corTreeString(allocP, "subscriptionId", v2SubIdOf(itemP->subId)));
    corTreeChildAdd(notificationP, dataP);   // the broker's "data", taken out of its Notification

    bodyInit(bodyP, 0, itemP->endpointUri, attrsFormat, tenant, servicePaths, allocP);
    bodyP->treeP = notificationP;

    *bodyVP = bodyP;
    return 1;
  }

  //
  // One notification per entity: the entity alone, or a custom notification
  //
  char** attrsV = NULL;

  if (custom && (format == LdFormatV2Values) && (itemP->notifAttrsV != NULL))
  {
    int n = 0;

    while (itemP->notifAttrsV[n] != NULL)
      ++n;

    attrsV = (char**) corAlloc(allocP, (n + 1) * sizeof(char*));
    for (int jx = 0; jx < n; jx++)
      attrsV[jx] = (char*) corLdCompact((contextP != NULL) ? contextP : corLdCoreContext(), itemP->notifAttrsV[jx], allocP);
    attrsV[n] = NULL;
  }

  LdNotifyBody* bodyV   = (LdNotifyBody*) corAlloc(allocP, entities * sizeof(LdNotifyBody));
  CorNode*      entityP = dataP->value.head;

  ix = 0;
  while (entityP != NULL)
  {
    CorNode* nextP = entityP->next;

    corTreeChildRemove(dataP, entityP);

    if (custom == true)
      customRender(&bodyV[ix], itemP, entityP, (contextV[ix] != NULL) ? contextV[ix] : entityP, contextP, tenant, servicePathV[ix], attrsV, allocP);
    else
    {
      bodyInit(&bodyV[ix], 0, itemP->endpointUri, attrsFormat, tenant, servicePathV[ix], allocP);
      bodyV[ix].treeP = entityP;
    }

    ++ix;
    entityP = nextP;
  }

  *bodyVP = bodyV;
  return ix;
}



// -----------------------------------------------------------------------------
//
// v2JexlMatch - a subscription's jexlExpression (x-ngsiv2-jexlExpression, the broker's ldSubV2JexlMatch) for the
//               entity entityP as stored: true only if it is true - a JEXL that fails is null (NGSIv2's failsafe). Its
//               context is a custom notification's macros' (macroLookup): id, type, service, servicePath, authToken
//               (""), the attributes' values and metadata - the entity whole, NGSIv2 normalized, compacted. The
//               entity is not changed.
//
bool v2JexlMatch(LdSubCacheItem* itemP, CorNode* entityP, const char* tenant)
{
  CorAlloc*     allocP   = &corRest.kalloc;
  CorNode*      ctxP     = corTreeClone(allocP, entityP);
  CorLdContext* contextP = (ldDefaultContextUrl != NULL) ? corLdContextFromUrl(ldDefaultContextUrl, allocP) : NULL;
  V2Projection  projection;

  ldEntityToApi(ctxP, allocP);

  const char* servicePath = servicePathOf(ctxP);           // before v2EntityFromLd drops the Scope

  memset(&projection, 0, sizeof(projection));
  projection.mdAll = true;

  v2EntityFromLd(ctxP, false, &projection, allocP);

  if (contextP != NULL)
    corLdCompactTreeWith(ctxP, contextP, allocP);
  else
    corLdCompactTree(ctxP, allocP);

  Macros   macros  = { ctxP, (tenant != NULL) ? tenant : "", servicePath, allocP, NULL, NULL, NULL };
  CorNode* resultP = v2JexlEval(itemP->v2JexlExpression, strlen(itemP->v2JexlExpression), macroLookup, &macros, allocP);

  return (resultP != NULL) && (resultP->type == CorBoolean) && (resultP->value.b == true);
}



// -----------------------------------------------------------------------------
//
// stringMembers - every member of an object a string
//
static bool stringMembers(CorNode* objectP)
{
  for (CorNode* memberP = objectP->value.head; memberP != NULL; memberP = memberP->next)
  {
    if (memberP->type != CorString)
      return false;
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// v2NotifyCustomCheck -
//
const char* v2NotifyCustomCheck(CorNode* hcP)
{
  if (hcP->type != CorObject)
    return "must be a JSON object";

  bool kafka  = (hcP->name != NULL) && (strcmp(hcP->name, "x-ngsiv2-kafkaCustom") == 0);
  bool mqtt   = (kafka == true) || ((hcP->name != NULL) && (strcmp(hcP->name, "x-ngsiv2-mqttCustom") == 0));   // a topic, no url
  int  bodies = 0;
  bool topic  = false;

  for (CorNode* memberP = hcP->value.head; memberP != NULL; memberP = memberP->next)
  {
    const char* name = memberP->name;

    if (mqtt && (strcmp(name, "topic") == 0))
    {
      if ((memberP->type != CorString) || (memberP->value.s[0] == 0))
        return "topic must be a non-empty string";
      topic = true;
    }
    else if (strcmp(name, "contextReferences") == 0)
    {
      if ((memberP->type != CorArray) || (memberP->value.head == NULL))
        return "contextReferences must be a non-empty array of { id, type }";

      for (CorNode* refP = memberP->value.head; refP != NULL; refP = refP->next)
      {
        CorNode* idP   = (refP->type == CorObject) ? corTreeLookup(refP, "id")   : NULL;
        CorNode* typeP = (refP->type == CorObject) ? corTreeLookup(refP, "type") : NULL;
        int      n     = 0;

        for (CorNode* mP = (refP->type == CorObject) ? refP->value.head : NULL; mP != NULL; mP = mP->next)
          ++n;

        if ((idP == NULL) || (typeP == NULL) || (n != 2) || (idP->type != CorString) || (typeP->type != CorString) || (idP->value.s[0] == 0) || (typeP->value.s[0] == 0))
          return "contextReferences: each item an object of two non-empty strings, id and type";
      }
    }
    else if (kafka && (strcmp(name, "key") == 0))
    {
      if (memberP->type != CorString)
        return "key must be a string";
    }
    else if (kafka && (strcmp(name, "headers") == 0))
    {
      if ((memberP->type != CorObject) || (memberP->value.head == NULL) || (stringMembers(memberP) == false))
        return "headers must be a non-empty object of strings";
    }
    else if (mqtt && (strcmp(name, "payload") != 0) && (strcmp(name, "json") != 0) && (strcmp(name, "ngsi") != 0))
      return (kafka == true) ? "unknown member - topic, key, headers, payload, json, ngsi, contextReferences" : "unknown member - topic, payload, json, ngsi, contextReferences";
    else if (strcmp(name, "url") == 0)
    {
      if ((memberP->type != CorString) || ((strncmp(memberP->value.s, "http://", 7) != 0) && (strncmp(memberP->value.s, "https://", 8) != 0)))
        return "url must be an http:// or https:// URL";

      if (corUriHasUserinfo(memberP->value.s) == true)   // nothing would send it: every notification would fail
        return "url: an http(s) URL has no user information (RFC 9110 4.2.4) - credentials go in headers (Authorization)";
    }
    else if (strcmp(name, "headers") == 0)
    {
      if ((memberP->type != CorObject) || (stringMembers(memberP) == false))
        return "headers must be an object of strings";
    }
    else if (strcmp(name, "qs") == 0)
    {
      if ((memberP->type != CorObject) || (stringMembers(memberP) == false))
        return "qs must be an object of strings";
    }
    else if (strcmp(name, "method") == 0)
    {
      static const char* methodV[] = { "GET", "PUT", "POST", "DELETE", "PATCH", "HEAD", "OPTIONS", NULL };
      bool               known     = false;

      if (memberP->type == CorString)
      {
        for (int ix = 0; (methodV[ix] != NULL) && (known == false); ix++)
          known = (strcmp(memberP->value.s, methodV[ix]) == 0);
      }

      if (known == false)
        return "method must be one of GET, PUT, POST, DELETE, PATCH, HEAD, OPTIONS";
    }
    else if (strcmp(name, "payload") == 0)
    {
      if ((memberP->type != CorString) && (memberP->type != CorNull))
        return "payload must be a string or null";
      ++bodies;
    }
    else if (strcmp(name, "json") == 0)
    {
      if ((memberP->type != CorObject) && (memberP->type != CorArray))
        return "json must be a JSON object or array";
      ++bodies;
    }
    else if (strcmp(name, "ngsi") == 0)
    {
      if (memberP->type != CorObject)
        return "ngsi must be a JSON object";

      for (CorNode* attrP = memberP->value.head; attrP != NULL; attrP = attrP->next)
      {
        bool idOrType = (strcmp(attrP->name, "id") == 0) || (strcmp(attrP->name, "type") == 0);

        if (idOrType && (attrP->type != CorString))
          return "ngsi: id and type must be strings";
        if (!idOrType && (attrP->type != CorObject))
          return "ngsi: an attribute must be a JSON object (value, type, metadata)";

        CorNode* mdP = idOrType ? NULL : corTreeLookup(attrP, "metadata");
        CorNode* epP = ((mdP != NULL) && (mdP->type == CorObject)) ? corTreeLookup(mdP, "evalPriority") : NULL;

        if (epP != NULL)
        {
          CorNode* vP = (epP->type == CorObject) ? corTreeLookup(epP, "value") : NULL;
          double   d  = (vP == NULL) ? 0 : (vP->type == CorInt) ? (double) vP->value.i : (vP->type == CorFloat) ? vP->value.f : 0;

          if ((d < 1) || (d > 100000))
            return "ngsi: metadata evalPriority must be a number from 1 to 100000";
        }
      }
      ++bodies;
    }
    else if (strcmp(name, "timeout") == 0)
    {
      if ((memberP->type != CorInt) || (memberP->value.i <= 0))
        return "timeout must be a positive integer (milliseconds)";
    }
    else
      return "unknown member - url, headers, qs, method, payload, json, ngsi, timeout, contextReferences";
  }

  if (bodies > 1)
    return "payload, json and ngsi: one of them";

  if (mqtt && (topic == false))
    return "topic is mandatory";

  return NULL;
}
