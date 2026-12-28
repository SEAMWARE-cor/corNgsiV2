//
// FILE            v2Subscriptions.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The /v2/subscriptions routes. An NGSIv2 subscription is an NGSI-LD Subscription that notifies in an NGSIv2 format
// (notification.format x-ngsiv2-*, README "Notifications in NGSIv2's formats"): the routes convert the NGSIv2 body to
// that Subscription and back, and call NGSI-LD's subscription operations - never the store. A subscription in an
// NGSI-LD format is not an NGSIv2 one: these routes do not show it (404).
//
// The conversion, NGSIv2 -> NGSI-LD (the same rules as the migration, coraine's tools/migrate/orionExport.py):
//
//   subject.entities[]           entities[]: id, idPattern; type, typePattern -> x-ngsiv2-typePattern; no type "*"
//   subject.condition.attrs      watchedAttributes
//   condition.expression         q and mq -> one NGSI-LD q (v2QToLd); georel, geometry, coords -> geoQ (geoproperty *)
//   condition.alterationTypes    notificationTrigger, x-ngsiv2-notifyOn (with notifyOnMetadataChange)
//   condition.jexlExpression     x-ngsiv2-jexlExpression (evaluated by v2JexlMatch, v2Notify.c)
//   Fiware-ServicePath           "/" -> "!scope" in q, "/a"... -> scopeQ, "/#" or none -> nothing
//   notification.http            endpoint uri, timeout
//   notification.httpCustom      endpoint uri + x-ngsiv2-httpCustom (its url, if it has macros, in the template)
//   notification.mqtt            endpoint mqtt[s]://[user[:passwd]@]host:port/<topic>, notifierInfo QoS, version 3.1.1,
//                                retain (MQTT-Retain); mqttCustom the same + x-ngsiv2-mqttCustom (topic, payload templates)
//   notification.attrs           notification.attributes; exceptAttrs -> notification.omit
//   notification.attrsFormat     notification.format x-ngsiv2-<attrsFormat> (default normalized)
//   notification.metadata        notification.x-ngsiv2-metadata
//   onlyChangedAttrs, covered    notification.x-ngsiv2-onlyChangedAttrs, x-ngsiv2-covered
//   notification.maxFailsLimit   x-ngsiv2-maxFailsLimit
//   expires, throttling          expiresAt, throttling
//   status                       inactive -> isActive false; oneshot -> oneshot true
//
#include <stdbool.h>                                     // bool
#include <string.h>                                      // strcmp, strncmp, strchr, strstr, strlen, memcpy
#include <strings.h>                                     // strcasecmp
#include <stdio.h>                                       // snprintf

#include "corTree/CorNode.h"                             // CorNode
#include "corTree/corTreeBuilder.h"                      // corTreeObject, corTreeArray, corTreeString, corTreeChildAdd, ...
#include "corTree/corTreeLookup.h"                       // corTreeLookup
#include "corTree/corTreeClone.h"                        // corTreeClone
#include "corRest/corRest.h"                             // corRest

#include "corNgsild/corNgsild.h"                         // corNgsild
#include "corNgsild/ldError.h"                           // ldError
#include "corNgsild/LdProblem.h"                         // LD_ERROR_*
#include "corNgsild/ldTermId.h"                          // ldNodeRename
#include "corJsonld/corLdCompact.h"                      // corLdCompact
#include "corJsonld/corLdExpand.h"                       // corLdExpand
#include "corJsonld/corLdInit.h"                         // corLdCoreContext

#include "serviceRoutines/postSubscriptions.h"          // postSubscriptions
#include "serviceRoutines/getSubscriptions.h"           // getSubscriptions
#include "serviceRoutines/getSubscription.h"            // getSubscription
#include "serviceRoutines/patchSubscription.h"          // patchSubscription
#include "serviceRoutines/deleteSubscription.h"         // deleteSubscription

#include "v2Headers.h"                                  // v2TenantSet, v2TenantCreateSet, v2HeaderValue
#include "v2Q.h"                                        // v2FeaturesCheck, v2FeatureOn, v2QToLd
#include "v2Geo.h"                                      // v2GeoToLd
#include "v2Notify.h"                                   // v2SubIdOf
#include "v2Options.h"                                  // v2OptionIs
#include "v2Subscriptions.h"                            // Own interface



// -----------------------------------------------------------------------------
//
// The NGSIv2 attrsFormats - each an NGSI-LD notification.format x-ngsiv2-<it>
//
static const char* attrsFormatV[] = { "normalized", "keyValues", "values", "simplifiedNormalized", "simplifiedKeyValues", NULL };



// -----------------------------------------------------------------------------
//
// badRequest - NGSIv2's 400; false, to return
//
static bool badRequest(const char* description, const char* what)
{
  ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", description, what);
  return false;
}



// -----------------------------------------------------------------------------
//
// notFound - NGSIv2's 404 of a subscription
//
static void notFound(void)
{
  ldError(404, LD_ERROR_RESOURCE_NOT_FOUND, "Not Found", "The requested subscription has not been found. Check id");
}



// -----------------------------------------------------------------------------
//
// str, add - a string member, a member added
//
static CorNode* str(const char* name, const char* value)
{
  return corTreeString(corRest.kallocP, name, value);
}

static void add(CorNode* containerP, CorNode* memberP)
{
  if (memberP != NULL)
    corTreeChildAdd(containerP, memberP);
}



// -----------------------------------------------------------------------------
//
// renamed - the member as it is (cloned), named name
//
static CorNode* renamed(CorNode* nodeP, const char* name)
{
  CorNode* cloneP = corTreeClone(corRest.kallocP, nodeP);

  ldNodeRename(cloneP, name);                            // its term id with it
  return cloneP;
}



// -----------------------------------------------------------------------------
//
// attrNames - an array of attribute names, named name, each name as GET /v2/entities gives it: compacted with the broker's
//             default user @context. A subscription can have them expanded in the store (a migrated one has)
//
static CorNode* attrNames(CorNode* arrayP, const char* name)
{
  CorNode* cloneP = renamed(arrayP, name);

  for (CorNode* nameP = cloneP->value.head; nameP != NULL; nameP = nameP->next)
  {
    const char* shortName = (nameP->type == CorString) ? corLdCompact(corNgsild.contextP, nameP->value.s, corRest.kallocP) : NULL;

    if (shortName != NULL)
      nameP->value.s = (char*) shortName;
  }

  return cloneP;
}



// -----------------------------------------------------------------------------
//
// ldNull - "urn:ngsi-ld:null": a PATCH removes the member
//
static CorNode* ldNull(const char* name)
{
  return str(name, "urn:ngsi-ld:null");
}



// -----------------------------------------------------------------------------
//
// stringArray - is it an array of non-empty strings?
//
static bool stringArray(CorNode* nodeP, const char* what)
{
  if (nodeP->type != CorArray)
    return badRequest("%s must be an array of strings", what);

  for (CorNode* itemP = nodeP->value.head; itemP != NULL; itemP = itemP->next)
  {
    if ((itemP->type != CorString) || (itemP->value.s[0] == 0))
      return badRequest("%s must be an array of non-empty strings", what);
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// isString, isBool, isNumber - the type of a member, else the 400
//
static bool isString(CorNode* nodeP, const char* what)
{
  return ((nodeP->type == CorString) && (nodeP->value.s[0] != 0)) ? true : badRequest("%s must be a non-empty string", what);
}

static bool isBool(CorNode* nodeP, const char* what)
{
  return (nodeP->type == CorBoolean) ? true : badRequest("%s must be a boolean", what);
}

static bool isNumber(CorNode* nodeP, const char* what)
{
  return ((nodeP->type == CorInt) || (nodeP->type == CorFloat)) ? true : badRequest("%s must be a number", what);
}



// -----------------------------------------------------------------------------
//
// ldSubIdOf - the NGSI-LD subscription id of an NGSIv2 one: a URI (urn:, http://...) as it is, else
//             urn:ngsi-ld:Subscription:<it> (the inverse of v2SubIdOf)
//
static char* ldSubIdOf(const char* v2Id)
{
  if ((strncmp(v2Id, "urn:", 4) == 0) || (strstr(v2Id, "://") != NULL))
    return (char*) v2Id;

  int   len = strlen(v2Id);
  char* id  = corAlloc(corRest.kallocP, sizeof("urn:ngsi-ld:Subscription:") + len);

  memcpy(id, "urn:ngsi-ld:Subscription:", sizeof("urn:ngsi-ld:Subscription:") - 1);
  memcpy(&id[sizeof("urn:ngsi-ld:Subscription:") - 1], v2Id, len + 1);

  return id;
}



// -----------------------------------------------------------------------------
//
// entitiesToLd - subject.entities as NGSI-LD's entities
//
static CorNode* entitiesToLd(CorNode* entitiesP)
{
  if ((entitiesP->type != CorArray) || (entitiesP->value.head == NULL))
  {
    badRequest("%s must be a non-empty array", "subject.entities");
    return NULL;
  }

  CorNode* ldEntitiesP = corTreeArray(corRest.kallocP, "entities");

  for (CorNode* v2P = entitiesP->value.head; v2P != NULL; v2P = v2P->next)
  {
    if (v2P->type != CorObject)
    {
      badRequest("%s: each entity must be a JSON object", "subject.entities");
      return NULL;
    }

    CorNode* selP        = corTreeObject(corRest.kallocP, NULL);
    CorNode* idP         = NULL;
    CorNode* idPatternP  = NULL;
    CorNode* typeP       = NULL;
    CorNode* typePatternP = NULL;

    for (CorNode* memberP = v2P->value.head; memberP != NULL; memberP = memberP->next)
    {
      if      (strcmp(memberP->name, "id")          == 0)  idP          = memberP;
      else if (strcmp(memberP->name, "idPattern")   == 0)  idPatternP   = memberP;
      else if (strcmp(memberP->name, "type")        == 0)  typeP        = memberP;
      else if (strcmp(memberP->name, "typePattern") == 0)  typePatternP = memberP;
      else
      {
        badRequest("subject.entities: unknown member /%s/", memberP->name);
        return NULL;
      }

      if (isString(memberP, memberP->name) == false)
        return NULL;
    }

    if ((idP != NULL) && (idPatternP != NULL))
    {
      badRequest("%s: id and idPattern - one of them", "subject.entities");
      return NULL;
    }

    if ((idP == NULL) && (idPatternP == NULL))
    {
      badRequest("%s: an entity needs id or idPattern", "subject.entities");
      return NULL;
    }

    if ((typeP != NULL) && (typePatternP != NULL))
    {
      badRequest("%s: type and typePattern - one of them", "subject.entities");
      return NULL;
    }

    add(selP, (idP != NULL) ? renamed(idP, "id") : renamed(idPatternP, "idPattern"));

    if (typeP != NULL)
      add(selP, renamed(typeP, "type"));
    else if ((typePatternP != NULL) && (strcmp(typePatternP->value.s, ".*") != 0))
      add(selP, renamed(typePatternP, "x-ngsiv2-typePattern"));
    else
      add(selP, str("type", "*"));                       // any type

    add(ldEntitiesP, selP);
  }

  return ldEntitiesP;
}



// -----------------------------------------------------------------------------
//
// namesCheck - the attribute names of arrayP (stringArray checked): each one as NGSI-LD takes an attribute's name -
//              expanded with the subscription's @context, the broker's default user @context (as the broker does once
//              the subscription is made). false: a name NGSI-LD refuses - raised (400), before anything is written.
//              starOk: "*" is every attribute (notification.attrs, beside the builtin ones it names)
//
// Before this a name the broker refused came to light only as it cached the subscription, already stored: 201 with
// the error as body.
//
static bool namesCheck(CorNode* arrayP, const char* what, bool starOk)
{
  CorLdContext* ctxP = (corNgsild.contextP != NULL) ? corNgsild.contextP : corLdCoreContext();

  for (CorNode* itemP = arrayP->value.head; itemP != NULL; itemP = itemP->next)
  {
    if (strcmp(itemP->value.s, "*") == 0)
    {
      if (starOk == true)
        continue;
      return badRequest("%s: '*' is no attribute name", what);
    }

    corLdExpand(ctxP, itemP->value.s, corRest.kallocP, NULL, NULL);

    if (corRest.out.problemType != NULL)
      return false;
  }

  return true;
}



// -----------------------------------------------------------------------------
//
// conditionToLd - subject.condition (conditionP: NULL - none) into the NGSI-LD subscription ldP: watchedAttributes, q,
//                 geoQ, notificationTrigger, x-ngsiv2-notifyOn; the service path's !scope and scopeQ. patch: what is not
//                 there is removed (urn:ngsi-ld:null)
//
static bool conditionToLd(CorNode* conditionP, CorNode* ldP, bool patch)
{
  CorNode* attrsP      = NULL;
  CorNode* expressionP = NULL;
  CorNode* altTypesP   = NULL;
  CorNode* notifyMdP   = NULL;
  CorNode* jexlP       = NULL;

  if (conditionP != NULL)
  {
    if (conditionP->type != CorObject)
      return badRequest("%s must be a JSON object", "subject.condition");

    for (CorNode* memberP = conditionP->value.head; memberP != NULL; memberP = memberP->next)
    {
      if      (strcmp(memberP->name, "attrs")                  == 0)  attrsP      = memberP;
      else if (strcmp(memberP->name, "expression")             == 0)  expressionP = memberP;
      else if (strcmp(memberP->name, "alterationTypes")        == 0)  altTypesP   = memberP;
      else if (strcmp(memberP->name, "notifyOnMetadataChange") == 0)  notifyMdP   = memberP;
      else if (strcmp(memberP->name, "jexlExpression")         == 0)  jexlP       = memberP;
      else
        return badRequest("subject.condition: unknown member /%s/", memberP->name);
    }
  }

  //
  // attrs - watchedAttributes
  //
  if ((attrsP != NULL) && ((stringArray(attrsP, "subject.condition.attrs") == false) || (namesCheck(attrsP, "subject.condition.attrs", false) == false)))
    return false;

  if ((attrsP != NULL) && (attrsP->value.head != NULL))
    add(ldP, renamed(attrsP, "watchedAttributes"));
  else if (patch == true)
    add(ldP, ldNull("watchedAttributes"));

  //
  // expression - q (with the service path's !scope) and geoQ
  //
  const char* q        = NULL;
  const char* mq       = NULL;
  const char* georel   = NULL;
  const char* geometry = NULL;
  const char* coords   = NULL;

  if (expressionP != NULL)
  {
    if (expressionP->type != CorObject)
      return badRequest("%s must be a JSON object", "subject.condition.expression");

    for (CorNode* memberP = expressionP->value.head; memberP != NULL; memberP = memberP->next)
    {
      if (memberP->type != CorString)
        return badRequest("subject.condition.expression: /%s/ must be a string", memberP->name);

      const char* v = (memberP->value.s[0] != 0) ? memberP->value.s : NULL;

      if      (strcmp(memberP->name, "q")        == 0)  q        = v;
      else if (strcmp(memberP->name, "mq")       == 0)  mq       = v;
      else if (strcmp(memberP->name, "georel")   == 0)  georel   = v;
      else if (strcmp(memberP->name, "geometry") == 0)  geometry = v;
      else if (strcmp(memberP->name, "coords")   == 0)  coords   = v;
      else
        return badRequest("subject.condition.expression: unknown member /%s/", memberP->name);
    }
  }

  char* ldQ = NULL;

  if (v2FeatureOn("q") == true)                          // NGSILD-Features: q - q is NGSI-LD's, as it is
  {
    if (mq != NULL)
      return badRequest("%s is NGSIv2's - with NGSILD-Features: q, NGSI-LD's q selects on sub-attributes (attr.metadata)", "mq");

    ldQ = (char*) q;
  }
  else if (((q != NULL) || (mq != NULL)) && ((ldQ = v2QToLd(q, mq)) == NULL))
    return false;

  const char* servicePath = v2HeaderValue("Fiware-ServicePath");

  if ((servicePath != NULL) && (strcmp(servicePath, "/") == 0))       // the root: entities with no Scope
  {
    if (ldQ == NULL)
      ldQ = (char*) "!scope";
    else
    {
      int   len   = strlen(ldQ);
      char* scope = corAlloc(corRest.kallocP, len + sizeof("();!scope"));

      scope[0] = '(';
      memcpy(&scope[1], ldQ, len);
      memcpy(&scope[1 + len], ");!scope", sizeof(");!scope"));
      ldQ = scope;
    }
  }

  if (ldQ != NULL)
    add(ldP, str("q", ldQ));
  else if (patch == true)
    add(ldP, ldNull("q"));

  if ((servicePath != NULL) && (servicePath[0] == '/') && (servicePath[1] != 0) && (strcmp(servicePath, "/#") != 0))
    add(ldP, str("scopeQ", servicePath));

  if ((georel != NULL) || (geometry != NULL) || (coords != NULL))
  {
    const char* ldGeorel;
    const char* ldGeometry;
    char*       ldCoordinates;

    if (v2GeoToLd(georel, geometry, coords, &ldGeorel, &ldGeometry, &ldCoordinates) == false)
      return false;

    CorNode* geoQP = corTreeObject(corRest.kallocP, "geoQ");

    add(geoQP, str("georel",      ldGeorel));
    add(geoQP, str("geometry",    ldGeometry));
    add(geoQP, str("coordinates", ldCoordinates));
    add(geoQP, str("geoproperty", "*"));                 // NGSIv2's geo-query: the entity's geo attribute, any name
    add(ldP, geoQP);
  }
  else if (patch == true)
    add(ldP, ldNull("geoQ"));

  //
  // alterationTypes - notificationTrigger, and x-ngsiv2-notifyOn for entityChange (README "Which updates notify")
  //
  bool create = false, update = false, change = false, del = false;

  if (altTypesP != NULL)
  {
    if (stringArray(altTypesP, "subject.condition.alterationTypes") == false)
      return false;

    for (CorNode* itemP = altTypesP->value.head; itemP != NULL; itemP = itemP->next)
    {
      if      (strcmp(itemP->value.s, "entityCreate") == 0)  create = true;
      else if (strcmp(itemP->value.s, "entityUpdate") == 0)  update = true;
      else if (strcmp(itemP->value.s, "entityChange") == 0)  change = true;
      else if (strcmp(itemP->value.s, "entityDelete") == 0)  del    = true;
      else
        return badRequest("subject.condition.alterationTypes: unknown alteration type '%s' - entityCreate, entityUpdate, entityChange or entityDelete", itemP->value.s);
    }
  }

  if ((altTypesP == NULL) || (altTypesP->value.head == NULL))   // NGSIv2's default: create and change
  {
    create = true;
    change = true;
  }

  if ((notifyMdP != NULL) && (isBool(notifyMdP, "subject.condition.notifyOnMetadataChange") == false))
    return false;

  CorNode* triggerP = corTreeArray(corRest.kallocP, "notificationTrigger");

  if (create == true)                       add(triggerP, str(NULL, "entityCreated"));
  if ((update == true) || (change == true)) add(triggerP, str(NULL, "entityUpdated"));
  if (del == true)                          add(triggerP, str(NULL, "entityDeleted"));

  add(ldP, triggerP);

  if ((change == true) && (update == false))
    add(ldP, str("x-ngsiv2-notifyOn", ((notifyMdP != NULL) && (notifyMdP->value.b == false)) ? "valueChange" : "change"));
  else if (patch == true)
    add(ldP, ldNull("x-ngsiv2-notifyOn"));

  //
  // jexlExpression - an entity notifies only if it is true for it; evaluated when an entity matches (v2JexlMatch)
  //
  if (jexlP != NULL)
  {
    if ((jexlP->type != CorString) || (jexlP->value.s[0] == 0))
      return badRequest("%s must be a non-empty string", "subject.condition.jexlExpression");

    add(ldP, str("x-ngsiv2-jexlExpression", jexlP->value.s));
  }
  else if (patch == true)
    add(ldP, ldNull("x-ngsiv2-jexlExpression"));

  return true;
}



// -----------------------------------------------------------------------------
//
// mqttEndpoint - notification.mqtt or (custom) mqttCustom as the NGSI-LD MQTT endpoint (TS 104 243):
//                mqtt[s]://[user[:passwd]@]host:port/<topic>, the topic as it is (a leading '/' kept), notifierInfo
//                MQTT-QoS, MQTT-Version mqtt3.1.1 (Orion's) and, for retain true, MQTT-Retain (an extension). mqttCustom:
//                its topic and payload, json or ngsi the template x-ngsiv2-mqttCustom - the uri's topic is the topic up
//                to its first macro
//
static CorNode* mqttEndpoint(CorNode* mqttP, bool custom)
{
  const char* what      = (custom == true) ? "notification.mqttCustom" : "notification.mqtt";
  const char* url       = NULL;
  const char* topic     = NULL;
  const char* user      = NULL;
  const char* passwd    = NULL;
  int         qos       = 0;
  bool        retain    = false;
  CorNode*    templateP = corTreeObject(corRest.kallocP, "x-ngsiv2-mqttCustom");

  for (CorNode* memberP = mqttP->value.head; memberP != NULL; memberP = memberP->next)
  {
    if ((strcmp(memberP->name, "url") == 0) || (strcmp(memberP->name, "topic") == 0) || (strcmp(memberP->name, "user") == 0) || (strcmp(memberP->name, "passwd") == 0))
    {
      if (isString(memberP, memberP->name) == false)
        return NULL;

      const char* s = memberP->value.s;

      if      (memberP->name[0] == 'u' && memberP->name[1] == 'r')  url    = s;
      else if (memberP->name[0] == 't')                             topic  = s;
      else if (memberP->name[0] == 'u')                             user   = s;
      else                                                          passwd = s;

      if (((memberP->name[0] == 'u' && memberP->name[1] == 's') || (memberP->name[0] == 'p')) && (strpbrk(s, ":@/") != NULL))
      {
        ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "%s.%s with ':', '@' or '/' - the endpoint URI cannot carry it", what, memberP->name);
        return NULL;
      }
    }
    else if (strcmp(memberP->name, "qos") == 0)
    {
      if ((memberP->type != CorInt) || (memberP->value.i < 0) || (memberP->value.i > 2))
      {
        badRequest("%s.qos must be 0, 1 or 2", what);
        return NULL;
      }
      qos = (int) memberP->value.i;
    }
    else if (strcmp(memberP->name, "retain") == 0)
    {
      if (memberP->type != CorBoolean)
      {
        badRequest("%s.retain must be a boolean", what);
        return NULL;
      }
      retain = memberP->value.b;
    }
    else if ((custom == true) && ((strcmp(memberP->name, "payload") == 0) || (strcmp(memberP->name, "json") == 0) || (strcmp(memberP->name, "ngsi") == 0) ||
                                   (strcmp(memberP->name, "contextReferences") == 0)))
      add(templateP, renamed(memberP, memberP->name));    // checked by the broker (v2NotifyCustomCheck)
    else
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "%s: unknown member /%s/", what, memberP->name);
      return NULL;
    }
  }

  if ((url == NULL) || (topic == NULL))
  {
    badRequest("%s needs url and topic", what);
    return NULL;
  }

  if (custom == true)                                    // the topic rendered for each notification
  {
    const char* macroP = strstr(topic, "${");

    add(templateP, str("topic", topic));

    if (macroP != NULL)
    {
      int   n      = macroP - topic;
      char* prefix = corAlloc(corRest.kallocP, n + 1);

      memcpy(prefix, topic, n);
      prefix[n] = 0;
      topic     = prefix;
    }
  }

  const char* hostP = strstr(url, "://");

  if (((strncmp(url, "mqtt://", 7) != 0) && (strncmp(url, "mqtts://", 8) != 0)) || (hostP[3] == 0) || (strchr(&hostP[3], '/') != NULL))
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "%s.url '%s' must be mqtt[s]://host[:port]", what, url);
    return NULL;
  }

  int   schemeLen = hostP + 3 - url;
  int   len       = strlen(url) + strlen(topic) + ((user != NULL) ? strlen(user) : 0) + ((passwd != NULL) ? strlen(passwd) : 0) + 8;
  char* uri       = corAlloc(corRest.kallocP, len);
  int   ix        = schemeLen;

  memcpy(uri, url, schemeLen);

  if (user != NULL)
  {
    int n = strlen(user);
    memcpy(&uri[ix], user, n);            ix += n;
    if (passwd != NULL)
    {
      uri[ix++] = ':';
      n = strlen(passwd);
      memcpy(&uri[ix], passwd, n);        ix += n;
    }
    uri[ix++] = '@';
  }

  int n = strlen(&hostP[3]);
  memcpy(&uri[ix], &hostP[3], n);         ix += n;
  uri[ix++] = '/';
  n = strlen(topic);
  memcpy(&uri[ix], topic, n + 1);

  char* qosBuf = corAlloc(corRest.kallocP, 4);
  snprintf(qosBuf, 4, "%d", qos);

  CorNode* endpointP = corTreeObject(corRest.kallocP, "endpoint");
  CorNode* infoP     = corTreeArray(corRest.kallocP, "notifierInfo");
  CorNode* qosP      = corTreeObject(corRest.kallocP, NULL);
  CorNode* versionP  = corTreeObject(corRest.kallocP, NULL);

  add(qosP,     str("key", "MQTT-QoS"));
  add(qosP,     str("value", qosBuf));
  add(versionP, str("key", "MQTT-Version"));
  add(versionP, str("value", "mqtt3.1.1"));
  add(infoP, qosP);
  add(infoP, versionP);

  if (retain == true)
  {
    CorNode* retainP = corTreeObject(corRest.kallocP, NULL);

    add(retainP, str("key", "MQTT-Retain"));
    add(retainP, str("value", "true"));
    add(infoP, retainP);
  }

  add(endpointP, str("uri", uri));
  add(endpointP, infoP);

  if (custom == true)
    add(endpointP, templateP);

  return endpointP;
}



// -----------------------------------------------------------------------------
//
// infoAdd - { key, value } added to a notifierInfo array
//
static void infoAdd(CorNode* infoP, const char* key, const char* value)
{
  CorNode* pairP = corTreeObject(corRest.kallocP, NULL);

  add(pairP, str("key", key));
  add(pairP, str("value", value));
  add(infoP, pairP);
}



// -----------------------------------------------------------------------------
//
// kafkaEndpoint - notification.kafka or (custom) kafkaCustom as the NGSI-LD Kafka endpoint: kafka://host[:port][,...]/<topic>
//                 and notifierInfo Kafka-Key, Kafka-User, Kafka-Password, Kafka-SASL-Mechanism, Kafka-Security-Protocol.
//                 kafkaCustom: its topic, key, headers and payload, json or ngsi the template x-ngsiv2-kafkaCustom - the
//                 uri's topic is the topic up to its first macro ("_" when it starts with one)
//
static CorNode* kafkaEndpoint(CorNode* kafkaP, bool custom)
{
  const char* what      = (custom == true) ? "notification.kafkaCustom" : "notification.kafka";
  const char* url       = NULL;
  const char* topic     = NULL;
  const char* key       = NULL;
  const char* user      = NULL;
  const char* passwd    = NULL;
  const char* mechanism = NULL;
  const char* protocol  = NULL;
  CorNode*    templateP = corTreeObject(corRest.kallocP, "x-ngsiv2-kafkaCustom");

  for (CorNode* memberP = kafkaP->value.head; memberP != NULL; memberP = memberP->next)
  {
    const char*  name = memberP->name;
    const char** toP  = (strcmp(name, "url")              == 0) ? &url       :
                        (strcmp(name, "topic")            == 0) ? &topic     :
                        (strcmp(name, "key")              == 0) ? &key       :
                        (strcmp(name, "user")             == 0) ? &user      :
                        (strcmp(name, "passwd")           == 0) ? &passwd    :
                        (strcmp(name, "saslMechanism")    == 0) ? &mechanism :
                        (strcmp(name, "securityProtocol") == 0) ? &protocol  : NULL;

    if (toP != NULL)
    {
      if ((toP == &key) && (memberP->type == CorNull))         // Orion's "no key", as leaving it out
        continue;

      if (isString(memberP, name) == false)
        return NULL;

      *toP = memberP->value.s;
    }
    else if ((custom == true) && ((strcmp(name, "payload") == 0) || (strcmp(name, "json") == 0) || (strcmp(name, "ngsi") == 0) ||
                                   (strcmp(name, "headers") == 0) || (strcmp(name, "contextReferences") == 0)))
      add(templateP, renamed(memberP, name));                  // checked by the broker (v2NotifyCustomCheck)
    else
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "%s: unknown member /%s/", what, name);
      return NULL;
    }
  }

  if ((url == NULL) || (topic == NULL))
  {
    badRequest("%s needs url and topic", what);
    return NULL;
  }

  if ((strncmp(url, "kafka://", 8) != 0) || (url[8] == 0) || (strchr(&url[8], '/') != NULL))
  {
    ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "%s.url '%s' must be kafka://host[:port][,host[:port]]", what, url);
    return NULL;
  }

  if ((user == NULL) != (passwd == NULL))
  {
    badRequest("%s: user and passwd go together", what);
    return NULL;
  }

  if ((user != NULL) && (mechanism == NULL))
  {
    badRequest("%s.saslMechanism is mandatory with user and passwd", what);
    return NULL;
  }

  if ((protocol != NULL) && (strcmp(protocol, "SASL_SSL") != 0) && (strcmp(protocol, "SASL_PLAINTEXT") != 0))
  {
    badRequest("%s.securityProtocol must be SASL_SSL or SASL_PLAINTEXT", what);
    return NULL;
  }

  if (custom == true)                                          // the topic and the key rendered for each notification
  {
    const char* macroP = strstr(topic, "${");

    add(templateP, str("topic", topic));

    if (key != NULL)
      add(templateP, str("key", key));

    if (macroP == topic)
      topic = "_";
    else if (macroP != NULL)
    {
      int   n      = macroP - topic;
      char* prefix = corAlloc(corRest.kallocP, n + 1);

      memcpy(prefix, topic, n);
      prefix[n] = 0;
      topic     = prefix;
    }
  }

  int   urlLen   = strlen(url);
  int   topicLen = strlen(topic);
  char* uri      = corAlloc(corRest.kallocP, urlLen + topicLen + 2);

  memcpy(uri, url, urlLen);
  uri[urlLen] = '/';
  memcpy(&uri[urlLen + 1], topic, topicLen + 1);

  CorNode* endpointP = corTreeObject(corRest.kallocP, "endpoint");
  CorNode* infoP     = corTreeArray(corRest.kallocP, "notifierInfo");

  if ((key != NULL) && (custom == false))
    infoAdd(infoP, "Kafka-Key", key);

  if (user != NULL)                                            // without a user Orion reads neither of the other two
  {
    infoAdd(infoP, "Kafka-User", user);
    infoAdd(infoP, "Kafka-Password", passwd);
    infoAdd(infoP, "Kafka-SASL-Mechanism", mechanism);
    infoAdd(infoP, "Kafka-Security-Protocol", (protocol != NULL) ? protocol : "SASL_SSL");
  }

  add(endpointP, str("uri", uri));

  if (infoP->value.head != NULL)
    add(endpointP, infoP);

  if (custom == true)
    add(endpointP, templateP);

  return endpointP;
}



// -----------------------------------------------------------------------------
//
// httpEndpoint - notification.http or httpCustom as the NGSI-LD endpoint; custom: httpCustom - its members but url the
//                template x-ngsiv2-httpCustom, its url too when it has macros (the endpoint's uri is then its
//                scheme://host/)
//
static CorNode* httpEndpoint(CorNode* httpP, bool custom)
{
  const char* what      = (custom == true) ? "notification.httpCustom" : "notification.http";
  CorNode*    urlP      = corTreeLookup(httpP, "url");
  CorNode*    endpointP = corTreeObject(corRest.kallocP, "endpoint");
  CorNode*    templateP = corTreeObject(corRest.kallocP, "x-ngsiv2-httpCustom");

  if ((urlP == NULL) || (isString(urlP, "url") == false))
  {
    if (urlP == NULL)
      badRequest("%s needs url", what);
    return NULL;
  }

  const char* url = urlP->value.s;

  if ((strncmp(url, "http://", 7) != 0) && (strncmp(url, "https://", 8) != 0))
  {
    badRequest("url '%s' must be http:// or https://", url);
    return NULL;
  }

  for (CorNode* memberP = httpP->value.head; memberP != NULL; memberP = memberP->next)
  {
    if (strcmp(memberP->name, "url") == 0)
      continue;

    if (strcmp(memberP->name, "timeout") == 0)
    {
      if ((memberP->type != CorInt) || (memberP->value.i < 0))
      {
        badRequest("%s.timeout must be an integer, 0 or more: milliseconds", what);
        return NULL;
      }

      add((custom == true) ? templateP : endpointP, renamed(memberP, "timeout"));
    }
    else if ((custom == true) && ((strcmp(memberP->name, "headers") == 0) || (strcmp(memberP->name, "qs") == 0) || (strcmp(memberP->name, "method") == 0) ||
                                   (strcmp(memberP->name, "payload") == 0) || (strcmp(memberP->name, "json") == 0) || (strcmp(memberP->name, "ngsi") == 0) ||
                                   (strcmp(memberP->name, "contextReferences") == 0)))
      add(templateP, renamed(memberP, memberP->name));    // checked by the broker (ldNotifyV2CustomCheck)
    else
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Bad Request", "%s: unknown member /%s/", what, memberP->name);
      return NULL;
    }
  }

  if ((custom == true) && (strstr(url, "${") != NULL))   // a url with macros: in the template; the uri its scheme://host/
  {
    const char* hostP = strstr(url, "://") + 3;
    const char* endP  = hostP;

    while ((*endP != 0) && (*endP != '/') && (*endP != '?'))
      ++endP;

    if (memchr(hostP, '$', endP - hostP) != NULL)
    {
      badRequest("notification.httpCustom.url '%s': the host cannot be a macro", url);
      return NULL;
    }

    int   len = endP - url;
    char* uri = corAlloc(corRest.kallocP, len + 2);

    memcpy(uri, url, len);
    uri[len]     = '/';
    uri[len + 1] = 0;

    add(templateP, str("url", url));
    url = uri;
  }

  add(endpointP, str("uri", url));

  if (custom == true)
    add(endpointP, templateP);

  return endpointP;
}



// -----------------------------------------------------------------------------
//
// notificationToLd - notification as NGSI-LD's notification (into ldP), and its maxFailsLimit as the subscription's
//                    x-ngsiv2-maxFailsLimit. patch: a maxFailsLimit not there is removed
//
static bool notificationToLd(CorNode* v2P, CorNode* ldP, bool patch)
{
  if (v2P->type != CorObject)
    return badRequest("%s must be a JSON object", "notification");

  CorNode*    ldNotifP   = corTreeObject(corRest.kallocP, "notification");
  CorNode*    endpointP  = NULL;
  CorNode*    attrsP     = NULL;
  CorNode*    exceptP    = NULL;
  CorNode*    maxFailsP  = NULL;
  const char* attrsFormat = "normalized";
  int         endpoints  = 0;

  for (CorNode* memberP = v2P->value.head; memberP != NULL; memberP = memberP->next)
  {
    const char* name = memberP->name;

    if ((strcmp(name, "http") == 0) || (strcmp(name, "httpCustom") == 0) || (strcmp(name, "mqtt") == 0) || (strcmp(name, "mqttCustom") == 0) ||
        (strcmp(name, "kafka") == 0) || (strcmp(name, "kafkaCustom") == 0))
    {
      if (memberP->type != CorObject)
        return badRequest("notification.%s must be a JSON object", name);

      endpointP = (name[0] == 'k') ? kafkaEndpoint(memberP, name[5] == 'C') : (name[0] == 'm') ? mqttEndpoint(memberP, name[4] == 'C') : httpEndpoint(memberP, name[4] == 'C');
      if (endpointP == NULL)
        return false;
      ++endpoints;
    }
    else if (strcmp(name, "attrs") == 0)
    {
      if ((stringArray(memberP, "notification.attrs") == false) || (namesCheck(memberP, "notification.attrs", true) == false))
        return false;
      attrsP = memberP;
    }
    else if (strcmp(name, "exceptAttrs") == 0)
    {
      if ((stringArray(memberP, "notification.exceptAttrs") == false) || (namesCheck(memberP, "notification.exceptAttrs", false) == false))
        return false;
      exceptP = memberP;
    }
    else if (strcmp(name, "attrsFormat") == 0)
    {
      if (isString(memberP, "notification.attrsFormat") == false)
        return false;

      int ix = 0;
      while ((attrsFormatV[ix] != NULL) && (strcmp(attrsFormatV[ix], memberP->value.s) != 0))
        ix++;

      if (attrsFormatV[ix] == NULL)
        return badRequest("notification.attrsFormat '%s': normalized, keyValues, values, simplifiedNormalized or simplifiedKeyValues", memberP->value.s);

      attrsFormat = memberP->value.s;
    }
    else if (strcmp(name, "metadata") == 0)
    {
      if (stringArray(memberP, "notification.metadata") == false)
        return false;
      if (memberP->value.head != NULL)
        add(ldNotifP, renamed(memberP, "x-ngsiv2-metadata"));
    }
    else if ((strcmp(name, "onlyChangedAttrs") == 0) || (strcmp(name, "covered") == 0))
    {
      if (isBool(memberP, name) == false)
        return false;
      if (memberP->value.b == true)
        add(ldNotifP, renamed(memberP, (name[0] == 'o') ? "x-ngsiv2-onlyChangedAttrs" : "x-ngsiv2-covered"));
    }
    else if (strcmp(name, "maxFailsLimit") == 0)
    {
      if ((memberP->type != CorInt) || (memberP->value.i < 0))
        return badRequest("%s must be an integer, 0 or more", "notification.maxFailsLimit");
      if (memberP->value.i > 0)
        maxFailsP = memberP;
    }
    else if ((strcmp(name, "timesSent") == 0) || (strcmp(name, "lastNotification") == 0) || (strcmp(name, "lastSuccess") == 0) ||
             (strcmp(name, "lastSuccessCode") == 0) || (strcmp(name, "lastFailure") == 0) || (strcmp(name, "lastFailureReason") == 0) ||
             (strcmp(name, "failsCounter") == 0))
      continue;                                           // the broker's, as a GET gives them: not written
    else
      return badRequest("notification: unknown member /%s/", name);
  }

  if (endpoints != 1)
    return badRequest("%s needs one of http, httpCustom, mqtt, mqttCustom, kafka, kafkaCustom", "notification");

  if ((attrsP != NULL) && (exceptP != NULL))
    return badRequest("%s: attrs and exceptAttrs - one of them", "notification");

  //
  // covered gives null to each attribute named the entity has not: with "*" (every attribute) there is none to name
  //
  if ((attrsP != NULL) && (corTreeLookup(ldNotifP, "x-ngsiv2-covered") != NULL))
  {
    for (CorNode* itemP = attrsP->value.head; itemP != NULL; itemP = itemP->next)
    {
      if (strcmp(itemP->value.s, "*") == 0)
        return badRequest("%s: covered names the attributes it covers - not '*'", "notification");
    }
  }

  int   fLen   = strlen(attrsFormat);
  char* format = corAlloc(corRest.kallocP, sizeof("x-ngsiv2-") + fLen);

  memcpy(format, "x-ngsiv2-", sizeof("x-ngsiv2-") - 1);
  memcpy(&format[sizeof("x-ngsiv2-") - 1], attrsFormat, fLen + 1);

  add(ldNotifP, str("format", format));

  if ((attrsP != NULL) && (attrsP->value.head != NULL))
    add(ldNotifP, renamed(attrsP, "attributes"));
  else if ((exceptP != NULL) && (exceptP->value.head != NULL))
    add(ldNotifP, renamed(exceptP, "omit"));

  add(ldNotifP, endpointP);
  add(ldP, ldNotifP);

  if (maxFailsP != NULL)
    add(ldP, renamed(maxFailsP, "x-ngsiv2-maxFailsLimit"));
  else if (patch == true)
    add(ldP, ldNull("x-ngsiv2-maxFailsLimit"));

  return true;
}



// -----------------------------------------------------------------------------
//
// subscriptionToLd - an NGSIv2 subscription (POST) or a part of one (PATCH: only the members it has) as NGSI-LD's;
//                    NULL: the 400 is set
//
static CorNode* subscriptionToLd(CorNode* v2P, bool patch)
{
  if ((v2P == NULL) || (v2P->type != CorObject))
  {
    badRequest("%s", "the subscription must be a JSON object");
    return NULL;
  }

  CorNode* ldP = corTreeObject(corRest.kallocP, NULL);
  CorNode* subjectP      = NULL;
  CorNode* notificationP = NULL;

  if (patch == false)
    add(ldP, str("type", "Subscription"));

  for (CorNode* memberP = v2P->value.head; memberP != NULL; memberP = memberP->next)
  {
    const char* name = memberP->name;

    if (strcmp(name, "description") == 0)
    {
      if (memberP->type != CorString)
      {
        badRequest("%s must be a string", "description");
        return NULL;
      }
      add(ldP, renamed(memberP, "description"));
    }
    else if (strcmp(name, "subject") == 0)
    {
      if (memberP->type != CorObject)
      {
        badRequest("%s must be a JSON object", "subject");
        return NULL;
      }
      subjectP = memberP;
    }
    else if (strcmp(name, "notification") == 0)
      notificationP = memberP;
    else if (strcmp(name, "expires") == 0)
    {
      if (isString(memberP, "expires") == false)
        return NULL;
      add(ldP, renamed(memberP, "expiresAt"));
    }
    else if (strcmp(name, "throttling") == 0)
    {
      if (isNumber(memberP, "throttling") == false)
        return NULL;

      double t = (memberP->type == CorInt) ? (double) memberP->value.i : memberP->value.f;

      if (t < 0)
      {
        badRequest("%s must be 0 or more", "throttling");
        return NULL;
      }

      if (t > 0)                                         // NGSIv2's 0 is no throttling: NGSI-LD's none
        add(ldP, renamed(memberP, "throttling"));
      else if (patch == true)
        add(ldP, ldNull("throttling"));
    }
    else if (strcmp(name, "status") == 0)
    {
      if (isString(memberP, "status") == false)
        return NULL;

      const char* s = memberP->value.s;

      if (strcmp(s, "active") == 0)
      {
        if (patch == true)
        {
          add(ldP, corTreeBoolean(corRest.kallocP, "isActive", true));
          add(ldP, corTreeBoolean(corRest.kallocP, "oneshot", false));
        }
      }
      else if (strcmp(s, "inactive") == 0)
        add(ldP, corTreeBoolean(corRest.kallocP, "isActive", false));
      else if (strcmp(s, "oneshot") == 0)
      {
        add(ldP, corTreeBoolean(corRest.kallocP, "oneshot", true));
        if (patch == true)
          add(ldP, corTreeBoolean(corRest.kallocP, "isActive", true));
      }
      else
      {
        badRequest("status '%s': active, inactive or oneshot", s);
        return NULL;
      }
    }
    else if (strcmp(name, "id") == 0)
    {
      badRequest("%s: the broker gives a subscription its id", "id");
      return NULL;
    }
    else
    {
      badRequest("Unrecognized field in JSON payload: /%s/", name);
      return NULL;
    }
  }

  if ((patch == false) && (subjectP == NULL))
  {
    badRequest("%s is mandatory", "subject");
    return NULL;
  }

  if ((patch == false) && (notificationP == NULL))
  {
    badRequest("%s is mandatory", "notification");
    return NULL;
  }

  if (subjectP != NULL)
  {
    CorNode* entitiesP  = corTreeLookup(subjectP, "entities");
    CorNode* conditionP = corTreeLookup(subjectP, "condition");

    for (CorNode* memberP = subjectP->value.head; memberP != NULL; memberP = memberP->next)
    {
      if ((strcmp(memberP->name, "entities") != 0) && (strcmp(memberP->name, "condition") != 0))
      {
        badRequest("subject: unknown member /%s/", memberP->name);
        return NULL;
      }
    }

    if (entitiesP == NULL)
    {
      badRequest("%s is mandatory", "subject.entities");
      return NULL;
    }

    CorNode* ldEntitiesP = entitiesToLd(entitiesP);

    if (ldEntitiesP == NULL)
      return NULL;

    add(ldP, ldEntitiesP);

    if (conditionToLd(conditionP, ldP, patch) == false)
      return NULL;
  }

  if ((notificationP != NULL) && (notificationToLd(notificationP, ldP, patch) == false))
    return NULL;

  return ldP;
}



// -----------------------------------------------------------------------------
//
// pairsCollect - the innermost arrays of GeoJSON coordinates (the [lon, lat] pairs), in document order: how many, in *pairsP,
//                and the arrays, in pairV - unless it is NULL
//
static void pairsCollect(CorNode* arrayP, CorNode** pairV, int* pairsP)
{
  if ((arrayP->type != CorArray) || (arrayP->value.head == NULL))
    return;

  if (arrayP->value.head->type != CorArray)
  {
    if (pairV != NULL)
      pairV[*pairsP] = arrayP;
    ++(*pairsP);
    return;
  }

  for (CorNode* itemP = arrayP->value.head; itemP != NULL; itemP = itemP->next)
    pairsCollect(itemP, pairV, pairsP);
}



// -----------------------------------------------------------------------------
//
// geoQToV2 - NGSI-LD's geoQ as NGSIv2's georel, geometry and coords, into expressionP
//
// near;maxDistance==N -> near;maxDistance:N, within -> coveredBy; Point -> point, LineString -> line, Polygon ->
// polygon (a box is stored as its polygon: it shows as one); [lon,lat] -> "lat,lon", pairs separated by ';'
//
static void geoQToV2(CorNode* geoQP, CorNode* expressionP)
{
  CorNode* georelP   = corTreeLookup(geoQP, "georel");
  CorNode* geometryP = corTreeLookup(geoQP, "geometry");
  CorNode* coordsP   = corTreeLookup(geoQP, "coordinates");

  if ((georelP == NULL) || (geometryP == NULL) || (coordsP == NULL) || (georelP->type != CorString) || (geometryP->type != CorString))
    return;

  //
  // georel
  //
  const char* ldRel  = georelP->value.s;
  char*       georel = corAlloc(corRest.kallocP, strlen(ldRel) + 16);
  int         ix     = 0;

  if (strncmp(ldRel, "within", 6) == 0)
  {
    memcpy(georel, "coveredBy", 9);
    ix = 9;
    ldRel += 6;
  }

  for (const char* s = ldRel; *s != 0; s++)
  {
    if ((s[0] == '=') && (s[1] == '='))                  // name==value -> name:value
    {
      georel[ix++] = ':';
      s++;
    }
    else
      georel[ix++] = *s;
  }
  georel[ix] = 0;

  //
  // geometry
  //
  const char* g = geometryP->value.s;
  const char* geometry = (strcmp(g, "Point") == 0) ? "point" : (strcmp(g, "LineString") == 0) ? "line" : (strcmp(g, "Polygon") == 0) ? "polygon" : g;

  //
  // coords: every [lon, lat] pair, in order, as "lat,lon"
  //
  int pairs = 0;

  pairsCollect(coordsP, NULL, &pairs);

  CorNode** pairV = (CorNode**) corAlloc(corRest.kallocP, (pairs + 1) * sizeof(CorNode*));

  pairs = 0;
  pairsCollect(coordsP, pairV, &pairs);

  char* coords = corAlloc(corRest.kallocP, 64 * pairs + 2);
  int   cIx    = 0;

  coords[0] = 0;
  for (int pIx = 0; pIx < pairs; pIx++)
  {
    CorNode* lonP = pairV[pIx]->value.head;
    CorNode* latP = (lonP != NULL) ? lonP->next : NULL;

    if ((lonP == NULL) || (latP == NULL))
      continue;

    double lon = (lonP->type == CorInt) ? (double) lonP->value.i : lonP->value.f;
    double lat = (latP->type == CorInt) ? (double) latP->value.i : latP->value.f;

    cIx += snprintf(&coords[cIx], 64, "%s%.15g,%.15g", (pIx == 0) ? "" : ";", lat, lon);
  }

  add(expressionP, str("georel",   georel));
  add(expressionP, str("geometry", geometry));
  add(expressionP, str("coords",   coords));
}



// -----------------------------------------------------------------------------
//
// kafkaToV2 - NGSI-LD's Kafka endpoint as NGSIv2's kafka or kafkaCustom; the password shown as *****
//
static void kafkaToV2(CorNode* endpointP, const char* uri, CorNode* v2NotifP)
{
  CorNode*    tplP   = corTreeLookup(endpointP, "x-ngsiv2-kafkaCustom");
  CorNode*    kafkaP = corTreeObject(corRest.kallocP, (tplP != NULL) ? "kafkaCustom" : "kafka");
  CorNode*    topicP = (tplP != NULL) ? corTreeLookup(tplP, "topic") : NULL;
  CorNode*    infoP  = corTreeLookup(endpointP, "notifierInfo");
  const char* slashP = strchr(&uri[8], '/');
  int         urlLen = (slashP != NULL) ? slashP - uri : (int) strlen(uri);
  char*       url    = corAlloc(corRest.kallocP, urlLen + 1);

  memcpy(url, uri, urlLen);
  url[urlLen] = 0;

  add(kafkaP, str("url", url));
  add(kafkaP, str("topic", (topicP != NULL) ? topicP->value.s : (slashP != NULL) ? slashP + 1 : ""));

  for (CorNode* pairP = (infoP != NULL) ? infoP->value.head : NULL; pairP != NULL; pairP = pairP->next)
  {
    CorNode* keyP   = corTreeLookup(pairP, "key");
    CorNode* valueP = corTreeLookup(pairP, "value");

    if ((keyP == NULL) || (valueP == NULL) || (keyP->type != CorString) || (valueP->type != CorString))
      continue;

    if      (strcasecmp(keyP->value.s, "Kafka-Key")               == 0) add(kafkaP, str("key",              valueP->value.s));
    else if (strcasecmp(keyP->value.s, "Kafka-User")              == 0) add(kafkaP, str("user",             valueP->value.s));
    else if (strcasecmp(keyP->value.s, "Kafka-Password")          == 0) add(kafkaP, str("passwd",           "*****"));
    else if (strcasecmp(keyP->value.s, "Kafka-SASL-Mechanism")    == 0) add(kafkaP, str("saslMechanism",    valueP->value.s));
    else if (strcasecmp(keyP->value.s, "Kafka-Security-Protocol") == 0) add(kafkaP, str("securityProtocol", valueP->value.s));
  }

  for (CorNode* memberP = (tplP != NULL) ? tplP->value.head : NULL; memberP != NULL; memberP = memberP->next)
  {
    if (strcmp(memberP->name, "topic") != 0)
      add(kafkaP, renamed(memberP, memberP->name));
  }

  add(v2NotifP, kafkaP);
}



// -----------------------------------------------------------------------------
//
// endpointToV2 - NGSI-LD's endpoint as NGSIv2's http, httpCustom, mqtt, mqttCustom, kafka or kafkaCustom (into v2NotifP); a password shown as
//                *****
//
static void endpointToV2(CorNode* endpointP, CorNode* v2NotifP)
{
  CorNode* uriP      = corTreeLookup(endpointP, "uri");
  CorNode* timeoutP  = corTreeLookup(endpointP, "timeout");
  CorNode* templateP = corTreeLookup(endpointP, "x-ngsiv2-httpCustom");

  if ((uriP == NULL) || (uriP->type != CorString))
    return;

  const char* uri = uriP->value.s;

  if (strncmp(uri, "kafka://", 8) == 0)
  {
    kafkaToV2(endpointP, uri, v2NotifP);
    return;
  }

  if (strncmp(uri, "mqtt", 4) == 0)
  {
    CorNode*    mqttTplP = corTreeLookup(endpointP, "x-ngsiv2-mqttCustom");
    CorNode*    mqttP  = corTreeObject(corRest.kallocP, (mqttTplP != NULL) ? "mqttCustom" : "mqtt");
    const char* hostP  = strstr(uri, "://") + 3;
    const char* atP    = strchr(hostP, '@');
    const char* slashP = strchr(hostP, '/');

    if ((atP != NULL) && (slashP != NULL) && (atP > slashP))
      atP = NULL;

    const char* hostStart = (atP != NULL) ? atP + 1 : hostP;
    int         schemeLen = hostP - uri;
    int         hostLen   = (slashP != NULL) ? slashP - hostStart : (int) strlen(hostStart);
    char*       url       = corAlloc(corRest.kallocP, schemeLen + hostLen + 1);

    memcpy(url, uri, schemeLen);
    memcpy(&url[schemeLen], hostStart, hostLen);
    url[schemeLen + hostLen] = 0;

    CorNode* tplTopicP = (mqttTplP != NULL) ? corTreeLookup(mqttTplP, "topic") : NULL;

    add(mqttP, str("url", url));
    add(mqttP, str("topic", (tplTopicP != NULL) ? tplTopicP->value.s : (slashP != NULL) ? slashP + 1 : ""));

    for (CorNode* infoP = corTreeLookup(endpointP, "notifierInfo") ? corTreeLookup(endpointP, "notifierInfo")->value.head : NULL; infoP != NULL; infoP = infoP->next)
    {
      CorNode* keyP   = corTreeLookup(infoP, "key");
      CorNode* valueP = corTreeLookup(infoP, "value");

      if ((keyP == NULL) || (valueP == NULL) || (keyP->type != CorString) || (valueP->type != CorString))
        continue;

      if (strcmp(keyP->value.s, "MQTT-QoS") == 0)
        add(mqttP, corTreeInteger(corRest.kallocP, "qos", valueP->value.s[0] - '0'));
      else if ((strcmp(keyP->value.s, "MQTT-Retain") == 0) && (strcmp(valueP->value.s, "true") == 0))
        add(mqttP, corTreeBoolean(corRest.kallocP, "retain", true));
    }

    for (CorNode* memberP = (mqttTplP != NULL) ? mqttTplP->value.head : NULL; memberP != NULL; memberP = memberP->next)
    {
      if (strcmp(memberP->name, "topic") != 0)
        add(mqttP, renamed(memberP, memberP->name));
    }

    if (atP != NULL)
    {
      const char* colonP = memchr(hostP, ':', atP - hostP);
      int         userLen = (colonP != NULL) ? colonP - hostP : atP - hostP;
      char*       user    = corAlloc(corRest.kallocP, userLen + 1);

      memcpy(user, hostP, userLen);
      user[userLen] = 0;

      add(mqttP, str("user", user));
      if (colonP != NULL)
        add(mqttP, str("passwd", "*****"));
    }

    add(v2NotifP, mqttP);
    return;
  }

  CorNode* httpP = corTreeObject(corRest.kallocP, (templateP != NULL) ? "httpCustom" : "http");
  CorNode* urlP  = (templateP != NULL) ? corTreeLookup(templateP, "url") : NULL;

  add(httpP, str("url", (urlP != NULL) ? urlP->value.s : uri));

  if (templateP != NULL)
  {
    for (CorNode* memberP = templateP->value.head; memberP != NULL; memberP = memberP->next)
    {
      if (strcmp(memberP->name, "url") != 0)
        add(httpP, renamed(memberP, memberP->name));
    }
  }

  if (timeoutP != NULL)
    add(httpP, renamed(timeoutP, "timeout"));

  add(v2NotifP, httpP);
}



// -----------------------------------------------------------------------------
//
// inParentheses - are the first n characters of q one parenthesis - "(a|b)", not "(a|b);(c|d)"? Those of a string do not count
//
static bool inParentheses(const char* q, int n)
{
  int  depth    = 0;
  bool inString = false;

  if (q[0] != '(')
    return false;

  for (int ix = 0; ix < n; ix++)
  {
    if (q[ix] == '"')
      inString = (inString == false);
    else if ((inString == false) && (q[ix] == '('))
      ++depth;
    else if ((inString == false) && (q[ix] == ')') && (--depth == 0))
      return (ix == n - 1);
  }

  return false;
}



// -----------------------------------------------------------------------------
//
// subscriptionToV2 - an NGSI-LD subscription (as NGSI-LD's GET gives it, compacted) as NGSIv2's; NULL: it notifies in
//                    no NGSIv2 format - not an NGSIv2 subscription
//
static CorNode* subscriptionToV2(CorNode* ldP)
{
  CorNode* ldNotifP = corTreeLookup(ldP, "notification");
  CorNode* formatP  = (ldNotifP != NULL) ? corTreeLookup(ldNotifP, "format") : NULL;

  if ((formatP == NULL) || (formatP->type != CorString) || (strncmp(formatP->value.s, "x-ngsiv2-", 9) != 0))
    return NULL;

  CorNode* v2P        = corTreeObject(corRest.kallocP, NULL);
  CorNode* subjectP   = corTreeObject(corRest.kallocP, "subject");
  CorNode* entitiesP  = corTreeArray(corRest.kallocP, "entities");
  CorNode* conditionP = corTreeObject(corRest.kallocP, "condition");
  CorNode* v2NotifP   = corTreeObject(corRest.kallocP, "notification");
  CorNode* idP        = corTreeLookup(ldP, "id");
  CorNode* nodeP;

  if (idP != NULL)
    add(v2P, str("id", v2SubIdOf(idP->value.s)));

  if ((nodeP = corTreeLookup(ldP, "description")) != NULL)
    add(v2P, renamed(nodeP, "description"));

  //
  // subject
  //
  if ((nodeP = corTreeLookup(ldP, "entities")) != NULL)
  {
    for (CorNode* selP = nodeP->value.head; selP != NULL; selP = selP->next)
    {
      CorNode* v2SelP = corTreeObject(corRest.kallocP, NULL);

      for (CorNode* memberP = selP->value.head; memberP != NULL; memberP = memberP->next)
      {
        if ((strcmp(memberP->name, "id") == 0) || (strcmp(memberP->name, "idPattern") == 0))
          add(v2SelP, renamed(memberP, memberP->name));
        else if ((strcmp(memberP->name, "type") == 0) && (strcmp(memberP->value.s, "*") != 0))
          add(v2SelP, renamed(memberP, "type"));
        else if (strcmp(memberP->name, "x-ngsiv2-typePattern") == 0)
          add(v2SelP, renamed(memberP, "typePattern"));
      }

      add(entitiesP, v2SelP);
    }
  }

  add(subjectP, entitiesP);

  CorNode* watchedP = corTreeLookup(ldP, "watchedAttributes");

  add(conditionP, (watchedP != NULL) ? attrNames(watchedP, "attrs") : corTreeArray(corRest.kallocP, "attrs"));

  CorNode* expressionP = corTreeObject(corRest.kallocP, "expression");
  CorNode* qP          = corTreeLookup(ldP, "q");

  if ((qP != NULL) && (qP->type == CorString))
  {
    const char* q   = qP->value.s;
    int         len = strlen(q);

    // the service path's "!scope" is no part of the user's q: "!scope", "<q>;!scope", "(<q>);!scope"
    if (strcmp(q, "!scope") == 0)
      q = NULL;
    else if ((len > (int) sizeof(";!scope") - 1) && (strcmp(&q[len - (sizeof(";!scope") - 1)], ";!scope") == 0))
    {
      int   n     = len - (sizeof(";!scope") - 1);
      int   start = 0;

      if (inParentheses(q, n) == true)
      {
        start = 1;
        n    -= 2;
      }

      char* inner = corAlloc(corRest.kallocP, n + 1);

      memcpy(inner, &q[start], n);
      inner[n] = 0;
      q = inner;
    }

    if (q != NULL)
      add(expressionP, str("q", q));
  }

  if ((nodeP = corTreeLookup(ldP, "geoQ")) != NULL)
    geoQToV2(nodeP, expressionP);

  if (expressionP->value.head != NULL)
    add(conditionP, expressionP);

  if (((nodeP = corTreeLookup(ldP, "x-ngsiv2-jexlExpression")) != NULL) && (nodeP->type == CorString))
    add(conditionP, str("jexlExpression", nodeP->value.s));

  //
  // notificationTrigger and x-ngsiv2-notifyOn as alterationTypes: NGSIv2's default (create and change) shows as none
  //
  CorNode*    triggerP = corTreeLookup(ldP, "notificationTrigger");
  CorNode*    notifyOnP = corTreeLookup(ldP, "x-ngsiv2-notifyOn");
  const char* notifyOn = ((notifyOnP != NULL) && (notifyOnP->type == CorString)) ? notifyOnP->value.s : NULL;
  bool        created  = false, updated = false, deleted = false, other = false;

  for (CorNode* itemP = (triggerP != NULL) ? triggerP->value.head : NULL; itemP != NULL; itemP = itemP->next)
  {
    if      (strcmp(itemP->value.s, "entityCreated") == 0)  created = true;
    else if (strcmp(itemP->value.s, "entityUpdated") == 0)  updated = true;
    else if (strcmp(itemP->value.s, "entityDeleted") == 0)  deleted = true;
    else                                                     other   = true;
  }

  bool isDefault = (triggerP == NULL) || ((created == true) && (updated == true) && (deleted == false) && (other == false) && (notifyOn != NULL) && (strcmp(notifyOn, "change") == 0));

  if (isDefault == false)
  {
    CorNode* altP = corTreeArray(corRest.kallocP, "alterationTypes");

    if (created == true)                          add(altP, str(NULL, "entityCreate"));
    if ((updated == true) && (notifyOn == NULL))  add(altP, str(NULL, "entityUpdate"));
    if ((updated == true) && (notifyOn != NULL))  add(altP, str(NULL, "entityChange"));
    if (deleted == true)                          add(altP, str(NULL, "entityDelete"));

    add(conditionP, altP);
  }

  if ((notifyOn != NULL) && (strcmp(notifyOn, "valueChange") == 0))
    add(conditionP, corTreeBoolean(corRest.kallocP, "notifyOnMetadataChange", false));

  add(subjectP, conditionP);
  add(v2P, subjectP);

  //
  // notification
  //
  CorNode* attributesP = corTreeLookup(ldNotifP, "attributes");
  CorNode* omitP       = corTreeLookup(ldNotifP, "omit");

  if (omitP != NULL)
    add(v2NotifP, attrNames(omitP, "exceptAttrs"));
  else
    add(v2NotifP, (attributesP != NULL) ? attrNames(attributesP, "attrs") : corTreeArray(corRest.kallocP, "attrs"));

  add(v2NotifP, str("attrsFormat", &formatP->value.s[9]));

  if ((nodeP = corTreeLookup(ldNotifP, "endpoint")) != NULL)
    endpointToV2(nodeP, v2NotifP);

  if ((nodeP = corTreeLookup(ldNotifP, "x-ngsiv2-metadata")) != NULL)
    add(v2NotifP, renamed(nodeP, "metadata"));

  nodeP = corTreeLookup(ldNotifP, "x-ngsiv2-onlyChangedAttrs");
  add(v2NotifP, corTreeBoolean(corRest.kallocP, "onlyChangedAttrs", (nodeP != NULL) && (nodeP->type == CorBoolean) && (nodeP->value.b == true)));

  nodeP = corTreeLookup(ldNotifP, "x-ngsiv2-covered");
  add(v2NotifP, corTreeBoolean(corRest.kallocP, "covered", (nodeP != NULL) && (nodeP->type == CorBoolean) && (nodeP->value.b == true)));

  if ((nodeP = corTreeLookup(ldP, "x-ngsiv2-maxFailsLimit")) != NULL)
    add(v2NotifP, renamed(nodeP, "maxFailsLimit"));

  if ((nodeP = corTreeLookup(ldNotifP, "timesSent")) != NULL)         add(v2NotifP, renamed(nodeP, "timesSent"));
  if ((nodeP = corTreeLookup(ldNotifP, "lastNotification")) != NULL)  add(v2NotifP, renamed(nodeP, "lastNotification"));
  if ((nodeP = corTreeLookup(ldNotifP, "lastSuccess")) != NULL)       add(v2NotifP, renamed(nodeP, "lastSuccess"));
  if ((nodeP = corTreeLookup(ldNotifP, "lastFailure")) != NULL)       add(v2NotifP, renamed(nodeP, "lastFailure"));

  add(v2P, v2NotifP);

  //
  // expires, status, throttling
  //
  if ((nodeP = corTreeLookup(ldP, "expiresAt")) != NULL)
    add(v2P, renamed(nodeP, "expires"));

  CorNode*    statusP  = corTreeLookup(ldP, "status");
  CorNode*    oneshotP = corTreeLookup(ldP, "oneshot");
  const char* ldStatus = ((statusP != NULL) && (statusP->type == CorString)) ? statusP->value.s : "active";
  const char* status;

  if      (strcmp(ldStatus, "expired") == 0)                                                                          status = "expired";
  else if (strcmp(ldStatus, "active") != 0)                                                                           status = "inactive";   // paused, stopped
  else if ((oneshotP != NULL) && (oneshotP->type == CorBoolean) && (oneshotP->value.b == true))                       status = "oneshot";
  else                                                                                                                 status = "active";

  add(v2P, str("status", status));

  if ((nodeP = corTreeLookup(ldP, "throttling")) != NULL)
    add(v2P, renamed(nodeP, "throttling"));

  return v2P;
}



// -----------------------------------------------------------------------------
//
// tenantSet - the request's tenant, for a request on one subscription: a tenant that does not exist has not got it (404)
//
static bool tenantSet(void)
{
  if (v2TenantSet(true) == true)
    return true;

  if (corRest.out.httpStatusCode == 404)
    notFound();

  return false;
}



// -----------------------------------------------------------------------------
//
// subscriptionRetrieve - the NGSIv2 subscription {subscriptionId} (wildcard 0, set to its NGSI-LD id), NGSI-LD form;
//                        NULL: the 404 - also for one that notifies in an NGSI-LD format
//
static CorNode* subscriptionRetrieve(void)
{
  int headerCount = corRest.out.headerCount;

  corRest.in.wildcard[0] = ldSubIdOf(corRest.in.wildcard[0]);
  getSubscription();

  CorNode* ldP = corRest.out.responseTree;

  if ((corRest.out.problemType != NULL) || (ldP == NULL) || (subscriptionToV2(ldP) == NULL))
  {
    if ((corRest.out.problemType == NULL) || (corRest.out.httpStatusCode == 404))
    {
      corRest.out.responseTree = NULL;                   // an NGSI-LD subscription: not shown
      corRest.out.headerCount  = headerCount;
      corNgsild.rawResponse    = false;
      notFound();
    }
    return NULL;
  }

  corRest.out.httpStatusCode = 200;
  corRest.out.responseTree   = NULL;
  corRest.out.headerCount    = headerCount;
  corNgsild.rawResponse      = false;

  return ldP;
}



// -----------------------------------------------------------------------------
//
// v2GetSubscriptions - GET /v2/subscriptions
//
// Every subscription of the tenant that notifies in an NGSIv2 format, whichever API created it; limit (default 20),
// offset, options=count (Fiware-Total-Count).
//
bool v2GetSubscriptions(void)
{
  if ((v2FeaturesCheck() == false) || (v2TenantSet(false) == false))
  {
    if ((corRest.out.problemType == NULL) && v2OptionIs("count"))   // no such tenant: no subscriptions
      v2CountHeader(0);

    return true;
  }

  int limit  = (corNgsild.limit > 0) ? corNgsild.limit : 20;
  int offset = corNgsild.offset;

  corNgsild.limit  = -1;                                   // all of them: the NGSIv2 ones are counted here
  corNgsild.offset = 0;
  corNgsild.count  = false;

  getSubscriptions();

  if (corRest.out.problemType != NULL)
    return true;

  CorNode* ldSubsP = corRest.out.responseTree;
  CorNode* arrayP  = corTreeArray(corRest.kallocP, NULL);
  int      n       = 0;

  for (CorNode* ldP = (ldSubsP != NULL) ? ldSubsP->value.head : NULL; ldP != NULL; ldP = ldP->next)
  {
    CorNode* v2P = subscriptionToV2(ldP);

    if (v2P == NULL)
      continue;

    if ((n >= offset) && (n < offset + limit))
      add(arrayP, v2P);

    n++;
  }

  if (v2OptionIs("count"))
    v2CountHeader(n);

  corRest.out.httpStatusCode = 200;
  corRest.out.responseTree   = arrayP;
  corNgsild.rawResponse      = true;

  return true;
}



// -----------------------------------------------------------------------------
//
// v2GetSubscription - GET /v2/subscriptions/{subscriptionId}
//
bool v2GetSubscription(void)
{
  if ((v2FeaturesCheck() == false) || (tenantSet() == false))
    return true;

  CorNode* ldP = subscriptionRetrieve();

  if (ldP == NULL)
    return true;

  corRest.out.responseTree = subscriptionToV2(ldP);
  corNgsild.rawResponse    = true;

  return true;
}



// -----------------------------------------------------------------------------
//
// v2PostSubscriptions - POST /v2/subscriptions
//
// The subscription made NGSI-LD's and created by NGSI-LD's Create Subscription, with the broker's default user
// @context (its jsonldContext): 201, Location /v2/subscriptions/{id}.
//
bool v2PostSubscriptions(void)
{
  if ((v2FeaturesCheck() == false) || (v2TenantCreateSet() == false))
    return true;

  CorNode* ldP = subscriptionToLd(corRest.in.requestTree, false);

  if (ldP == NULL)
    return true;

  corRest.in.requestTree = ldP;
  postSubscriptions();

  if (corRest.out.httpStatusCode != 201)
    return true;

  for (int ix = 0; ix < corRest.out.headerCount; ix++)
  {
    if (strcmp(corRest.out.headerV[ix].key, "Location") != 0)
      continue;

    const char* ldId = strrchr(corRest.out.headerV[ix].value, '/') + 1;
    const char* v2Id = v2SubIdOf(ldId);
    int         len  = strlen(v2Id);
    char*       loc  = corAlloc(corRest.kallocP, sizeof("/v2/subscriptions/") + len);

    memcpy(loc, "/v2/subscriptions/", sizeof("/v2/subscriptions/") - 1);
    memcpy(&loc[sizeof("/v2/subscriptions/") - 1], v2Id, len + 1);

    corRest.out.headerV[ix].value = loc;
  }

  corRest.out.responseTree = NULL;

  return true;
}



// -----------------------------------------------------------------------------
//
// v2PatchSubscription - PATCH /v2/subscriptions/{subscriptionId}
//
// The members given, made NGSI-LD's, by NGSI-LD's Update Subscription: subject replaces the entities and condition
// (what the new condition has not is removed), notification the notification. 204.
//
bool v2PatchSubscription(void)
{
  if ((v2FeaturesCheck() == false) || (tenantSet() == false))
    return true;

  CorNode* ldP = subscriptionToLd(corRest.in.requestTree, true);

  if ((ldP == NULL) || (subscriptionRetrieve() == NULL))
    return true;

  corRest.in.requestTree = ldP;
  patchSubscription();

  return true;
}



// -----------------------------------------------------------------------------
//
// v2DeleteSubscription - DELETE /v2/subscriptions/{subscriptionId}
//
bool v2DeleteSubscription(void)
{
  if ((v2FeaturesCheck() == false) || (tenantSet() == false))
    return true;

  if (subscriptionRetrieve() == NULL)
    return true;

  deleteSubscription();

  return true;
}
