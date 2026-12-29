//
// FILE            v2SubscriptionsTest.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// GET /v2/subscriptions/{id}: an NGSI-LD subscription, as the broker gives it, and the NGSIv2 one
//
#include <stdio.h>                                       // snprintf
#include <string.h>                                      // strcmp

#include "corBase/corUnitTest.h"                         // COR_TEST, COR_CHECK*
#include "corRest/corRest.h"                             // corRest
#include "corTree/corTreeLookup.h"                       // corTreeLookup

#include "v2Subscriptions.h"                             // v2GetSubscription, v2PostSubscriptions

#include "broker.h"                                      // brokerRequest, brokerRoutine, brokerTree, brokerJson



static const char* ldSubscription = NULL;

static void subscriptionGive(const char* name)
{
  if (strcmp(name, "getSubscription") == 0)
    corRest.out.responseTree = brokerTree(ldSubscription);
}


// toV2 - the member (NULL: all) of the NGSIv2 subscription GET gives for an NGSI-LD one
static const char* toV2(const char* json, const char* member, const char* subMember)
{
  ldSubscription = json;
  brokerRoutine  = subscriptionGive;

  brokerRequest(NULL);
  corRest.in.wildcard[0] = "1";
  v2GetSubscription();

  CorNode* v2P = corRest.out.responseTree;

  if ((v2P != NULL) && (member != NULL))
    v2P = corTreeLookup(v2P, member);
  if ((v2P != NULL) && (subMember != NULL))
    v2P = corTreeLookup(v2P, subMember);

  return brokerJson(v2P);
}


static const char* conditionOfQ(const char* q)
{
  char json[512];

  snprintf(json, sizeof(json), "{ \"q\": \"%s\", \"notification\": { \"format\": \"x-ngsiv2-normalized\" } }", q);
  return toV2(json, "subject", "condition");
}


COR_TEST(theServicePathIsNoPartOfQ)
{
  static const struct { const char* ldQ; const char* condition; } caseV[] =
  {
    { "!scope",                              "{\"attrs\":[]}" },
    { "a==1",                                "{\"attrs\":[],\"expression\":{\"q\":\"a==1\"}}" },
    { "a==1;b;!scope",                       "{\"attrs\":[],\"expression\":{\"q\":\"a==1;b\"}}" },
    { "(a|b);!scope",                        "{\"attrs\":[],\"expression\":{\"q\":\"a|b\"}}" },
    { "(a|b);(c|d);!scope",                  "{\"attrs\":[],\"expression\":{\"q\":\"(a|b);(c|d)\"}}" },
    { "((a|b);(c|d));!scope",                "{\"attrs\":[],\"expression\":{\"q\":\"(a|b);(c|d)\"}}" },
    { "(a==\\\")\\\"|b);!scope",             "{\"attrs\":[],\"expression\":{\"q\":\"a==\\\")\\\"|b\"}}" },
    { "(a==\\\"(\\\"|b);c;!scope",           "{\"attrs\":[],\"expression\":{\"q\":\"(a==\\\"(\\\"|b);c\"}}" },
    { "(a;!scope",                           "{\"attrs\":[],\"expression\":{\"q\":\"(a\"}}" }
  };

  for (int ix = 0; ix < (int) (sizeof(caseV) / sizeof(caseV[0])); ix++)
    COR_CHECK_STR(conditionOfQ(caseV[ix].ldQ), caseV[ix].condition);
}


#define NOTIFICATION(endpoint)  "{ \"notification\": { \"format\": \"x-ngsiv2-normalized\", \"endpoint\": " endpoint " } }"

COR_TEST(endpoints)
{
  COR_CHECK_STR(toV2(NOTIFICATION("{ \"uri\": \"http://h/p\", \"timeout\": 5 }"), "notification", "http"), "{\"url\":\"http://h/p\",\"timeout\":5}");
  COR_CHECK_STR(toV2(NOTIFICATION("{ \"uri\": 7 }"), "notification", "http"), "null");
  COR_CHECK_STR(toV2(NOTIFICATION("{ \"uri\": \"mqtt://u:p@h:1/t/@x\", \"notifierInfo\": [ { \"key\": \"MQTT-QoS\", \"value\": \"1\" }, { \"key\": \"MQTT-QoS\" }, { \"key\": \"MQTT-Retain\", \"value\": \"true\" } ] }"),
                     "notification", "mqtt"), "{\"url\":\"mqtt://h:1\",\"topic\":\"t/@x\",\"qos\":1,\"retain\":true,\"user\":\"u\",\"passwd\":\"*****\"}");
  COR_CHECK_STR(toV2(NOTIFICATION("{ \"uri\": \"mqtts://h/t@x\" }"), "notification", "mqtt"), "{\"url\":\"mqtts://h\",\"topic\":\"t@x\"}");
  COR_CHECK_STR(toV2(NOTIFICATION("{ \"uri\": \"kafka://h:9/t\", \"notifierInfo\": [ { \"key\": \"Kafka-Key\" }, { \"key\": \"Kafka-Password\", \"value\": \"secret\" } ] }"),
                     "notification", "kafka"), "{\"url\":\"kafka://h:9\",\"topic\":\"t\",\"passwd\":\"*****\"}");
}


#define GEOQ(geoQ)  "{ \"geoQ\": " geoQ ", \"notification\": { \"format\": \"x-ngsiv2-normalized\" } }"

static const char* expression(const char* json)
{
  toV2(json, "subject", "condition");

  CorNode* conditionP = corTreeLookup(corTreeLookup(corRest.out.responseTree, "subject"), "condition");

  return brokerJson(corTreeLookup(conditionP, "expression"));
}

COR_TEST(geoQueries)
{
  COR_CHECK_STR(expression(GEOQ("{ \"georel\": \"near;maxDistance==10\", \"geometry\": \"Point\", \"coordinates\": [ -3, 40.5 ] }")),
                "{\"georel\":\"near;maxDistance:10\",\"geometry\":\"point\",\"coords\":\"40.5,-3\"}");
  COR_CHECK_STR(expression(GEOQ("{ \"georel\": \"within\", \"geometry\": \"Polygon\", \"coordinates\": [ [ [ 0, 0 ], [ 1, 0 ], [ 1, 1 ], [ 0, 0 ] ] ] }")),
                "{\"georel\":\"coveredBy\",\"geometry\":\"polygon\",\"coords\":\"0,0;0,1;1,1;0,0\"}");
  COR_CHECK_STR(expression(GEOQ("{ \"georel\": \"intersects\", \"geometry\": \"LineString\", \"coordinates\": [ [ 0, 0 ], [ 1 ], [ 1, 1 ] ] }")),
                "{\"georel\":\"intersects\",\"geometry\":\"line\",\"coords\":\"0,0;1,1\"}");
  COR_CHECK_STR(expression(GEOQ("{ \"georel\": \"intersects\", \"geometry\": \"Point\", \"coordinates\": [] }")),
                "{\"georel\":\"intersects\",\"geometry\":\"point\",\"coords\":\"\"}");
  COR_CHECK_STR(expression(GEOQ("{ \"georel\": \"intersects\", \"geometry\": \"Point\" }")), "null");
}


COR_TEST(oneThatNotifiesInAnNgsiLdFormat)
{
  COR_CHECK_STR(toV2("{ \"notification\": { \"format\": \"normalized\" } }", NULL, NULL), "null");
  COR_CHECK_INT(corRest.out.httpStatusCode, 404);
  COR_CHECK_STR(toV2("{}", NULL, NULL), "null");
  COR_CHECK_INT(corRest.out.httpStatusCode, 404);
}


static void errorGive(const char* name)
{
  corRest.out.httpStatusCode = 500;
  corRest.out.problemType    = "x";
}

COR_TEST(theBrokersErrors)
{
  brokerRoutine = errorGive;

  brokerRequest(NULL);
  corRest.in.wildcard[0] = "1";
  COR_CHECK(v2GetSubscription() == true);
  COR_CHECK_INT(corRest.out.httpStatusCode, 500);

  brokerRequest(NULL);
  COR_CHECK(v2GetSubscriptions() == true);
  COR_CHECK_INT(corRest.out.httpStatusCode, 500);
  COR_CHECK(corRest.out.responseTree == NULL);
}


static void locationGive(const char* name)
{
  corRest.out.httpStatusCode = 201;
  corRest.out.headerCount    = 2;

  corRest.out.headerV[0].key   = "X-Other";
  corRest.out.headerV[0].value = "/a/urn:ngsi-ld:Subscription:9";
  corRest.out.headerV[1].key   = "Location";
  corRest.out.headerV[1].value = "/ngsi-ld/v1/subscriptions/urn:ngsi-ld:Subscription:9";
}

COR_TEST(theLocationOfANewOne)
{
  brokerRoutine = locationGive;
  brokerRequest("{ \"subject\": { \"entities\": [ { \"idPattern\": \".*\" } ] }, \"notification\": { \"http\": { \"url\": \"http://h\" } } }");

  COR_CHECK(v2PostSubscriptions() == true);
  COR_CHECK_STR(corRest.out.headerV[0].value, "/a/urn:ngsi-ld:Subscription:9");
  COR_CHECK_STR(corRest.out.headerV[1].value, "/v2/subscriptions/9");
}
