//
// FILE            v2NotifyTest.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// v2NotifyCustomCheck: what is wrong with a custom notification's template - NULL: nothing. v2NotifyRender: what a template cannot
// put in the notification's request, and how large it can make it
//
#include <stdio.h>                                       // sprintf
#include <stdlib.h>                                      // malloc, free
#include <string.h>                                      // memset, strlen

#include "corBase/corUnitTest.h"                         // COR_TEST, COR_CHECK*
#include "corRest/CorRestState.h"                        // corRest
#include "corTree/corTreeLookup.h"                       // corTreeLookup

#include "v2Jexl.h"                                      // v2DeeperThan
#include "v2Notify.h"                                    // v2NotifyCustomCheck, v2SubIdOf

#include "mocks.h"                                       // timeMock
#include "broker.h"                                      // brokerRequest, brokerTree



typedef struct Case
{
  const char* json;
  const char* error;
} Case;


static void casesCheck(const char* name, const Case* caseV, int cases)
{
  brokerRequest(NULL);

  for (int ix = 0; ix < cases; ix++)
  {
    CorNode* templateP = brokerTree(caseV[ix].json);

    templateP->name = (char*) name;
    COR_CHECK_STR(v2NotifyCustomCheck(templateP), caseV[ix].error);
  }
}

#define CASES(name, ...)  do { static const Case caseV[] = { __VA_ARGS__ }; casesCheck(name, caseV, sizeof(caseV) / sizeof(caseV[0])); } while (0)



COR_TEST(httpCustom)
{
  CASES("x-ngsiv2-httpCustom",
        { "{}", NULL },
        { "{ \"url\": \"https://h/p\", \"headers\": {}, \"qs\": { \"a\": \"b\" }, \"method\": \"PATCH\", \"timeout\": 1, \"payload\": null }", NULL },
        { "[]", "must be a JSON object" },
        { "{ \"url\": 1 }", "url must be an http:// or https:// URL" },
        { "{ \"url\": \"ftp://h\" }", "url must be an http:// or https:// URL" },
        { "{ \"url\": \"http://u:p@h/\" }", "url: an http(s) URL has no user information (RFC 9110 4.2.4) - credentials go in headers (Authorization)" },
        { "{ \"headers\": { \"a\": 1 } }", "headers must be an object of strings" },
        { "{ \"headers\": { \"X-A.b_1\": \"\" } }", NULL },
        { "{ \"headers\": { \"a b\": \"\" } }", "headers: a name has a character that the name of an HTTP header cannot have" },
        { "{ \"headers\": { \"a\\r\\nb\": \"\" } }", "headers: a name has a character that the name of an HTTP header cannot have" },
        { "{ \"headers\": { \"\": \"\" } }", "headers: a name has a character that the name of an HTTP header cannot have" },
        { "{ \"qs\": [] }", "qs must be an object of strings" },
        { "{ \"method\": \"get\" }", "method must be one of GET, PUT, POST, DELETE, PATCH, HEAD, OPTIONS" },
        { "{ \"method\": 1 }", "method must be one of GET, PUT, POST, DELETE, PATCH, HEAD, OPTIONS" },
        { "{ \"payload\": 1 }", "payload must be a string or null" },
        { "{ \"json\": \"a\" }", "json must be a JSON object or array" },
        { "{ \"json\": [], \"ngsi\": {} }", "payload, json and ngsi: one of them" },
        { "{ \"timeout\": 0 }", "timeout must be a positive integer (milliseconds)" },
        { "{ \"timeout\": \"1\" }", "timeout must be a positive integer (milliseconds)" },
        { "{ \"topic\": \"t\" }", "unknown member - url, headers, qs, method, payload, json, ngsi, timeout, contextReferences" });
}


COR_TEST(ngsiTemplate)
{
  CASES("x-ngsiv2-httpCustom",
        { "{ \"ngsi\": { \"id\": \"a\", \"type\": \"b\", \"c\": { \"value\": 1, \"metadata\": { \"evalPriority\": { \"value\": 1.5 } } } } }", NULL },
        { "{ \"ngsi\": [] }", "ngsi must be a JSON object" },
        { "{ \"ngsi\": { \"id\": 1 } }", "ngsi: id and type must be strings" },
        { "{ \"ngsi\": { \"c\": 1 } }", "ngsi: an attribute must be a JSON object (value, type, metadata)" },
        { "{ \"ngsi\": { \"c\": { \"metadata\": { \"evalPriority\": 1 } } } }", "ngsi: metadata evalPriority must be a number from 1 to 100000" },
        { "{ \"ngsi\": { \"c\": { \"metadata\": { \"evalPriority\": { \"value\": 100001 } } } } }", "ngsi: metadata evalPriority must be a number from 1 to 100000" },
        { "{ \"ngsi\": { \"c\": { \"metadata\": { \"evalPriority\": { \"value\": \"1\" } } } } }", "ngsi: metadata evalPriority must be a number from 1 to 100000" });
}


COR_TEST(contextReferences)
{
  CASES("x-ngsiv2-httpCustom",
        { "{ \"contextReferences\": [ { \"id\": \"${a}\", \"type\": \"b\" } ] }", NULL },
        { "{ \"contextReferences\": [] }", "contextReferences must be a non-empty array of { id, type }" },
        { "{ \"contextReferences\": {} }", "contextReferences must be a non-empty array of { id, type }" },
        { "{ \"contextReferences\": [ \"a\" ] }", "contextReferences: each item an object of two non-empty strings, id and type" },
        { "{ \"contextReferences\": [ { \"id\": \"a\" } ] }", "contextReferences: each item an object of two non-empty strings, id and type" },
        { "{ \"contextReferences\": [ { \"id\": \"a\", \"type\": \"\" } ] }", "contextReferences: each item an object of two non-empty strings, id and type" },
        { "{ \"contextReferences\": [ { \"id\": \"a\", \"type\": \"b\", \"c\": \"d\" } ] }", "contextReferences: each item an object of two non-empty strings, id and type" });
}


COR_TEST(mqttCustom)
{
  CASES("x-ngsiv2-mqttCustom",
        { "{ \"topic\": \"t/${id}\", \"payload\": \"a\" }", NULL },
        { "{ \"payload\": \"a\" }", "topic is mandatory" },
        { "{ \"topic\": \"\" }", "topic must be a non-empty string" },
        { "{ \"topic\": 1 }", "topic must be a non-empty string" },
        { "{ \"topic\": \"t\", \"url\": \"http://h\" }", "unknown member - topic, payload, json, ngsi, contextReferences" });
}


COR_TEST(kafkaCustom)
{
  CASES("x-ngsiv2-kafkaCustom",
        { "{ \"topic\": \"t\", \"key\": \"\", \"headers\": { \"a\": \"b\" }, \"json\": {} }", NULL },
        { "{ \"key\": \"k\" }", "topic is mandatory" },
        { "{ \"topic\": \"t\", \"key\": 1 }", "key must be a string" },
        { "{ \"topic\": \"t\", \"headers\": {} }", "headers must be a non-empty object of strings" },
        { "{ \"topic\": \"t\", \"qs\": {} }", "unknown member - topic, key, headers, payload, json, ngsi, contextReferences" });
}


COR_TEST(theIdOfASubscription)
{
  COR_CHECK_STR(v2SubIdOf("urn:ngsi-ld:Subscription:5"), "5");
  COR_CHECK_STR(v2SubIdOf("urn:other:5"), "urn:other:5");
}



//
// render - the custom notification of a Room with the attribute s, by a template
//
static LdNotifyBody* render(const char* templateJson, const char* s)
{
  static LdSubCacheItem item;
  LdNotifyBody*         bodyP = NULL;

  brokerRequest(NULL);
  memset(&item, 0, sizeof(item));

  item.subId        = "urn:ngsi-ld:Subscription:1";
  item.endpointUri  = "http://receiver/";
  item.format       = LdFormatV2Normalized;
  item.v2HttpCustom = brokerTree(templateJson);

  CorNode* dataP  = brokerTree("[ { \"id\": \"urn:ngsi-ld:Room:1\", \"type\": \"Room\", \"s\": { \"type\": \"Property\", \"value\": \"\" } } ]");
  CorNode* valueP = corTreeLookup(corTreeLookup(dataP->value.head, "s"), "value");

  valueP->value.s = (char*) s;
  COR_CHECK_INT(v2NotifyRender(&item, dataP, NULL, &bodyP, corRest.kallocP), 1);

  return bodyP;
}

static const char* header(LdNotifyBody* bodyP, const char* name)
{
  for (int ix = 0; ix < bodyP->headerN; ix++)
  {
    if (strcmp(bodyP->headerNameV[ix], name) == 0)
      return bodyP->headerValueV[ix];
  }
  return NULL;
}


COR_TEST(aLineBreakEndsNoHeader)
{
  LdNotifyBody* bodyP = render("{ \"url\": \"http://receiver/${s}\", \"headers\": { \"X-S\": \"<${s}>\", \"Content-Type\": \"text/${s}\" }, \"payload\": \"${s}\" }",
                               "a\r\nX-B: b\tc\x7f");

  COR_CHECK_STR(header(bodyP, "X-S"), "<a  X-B: b\tc >");
  COR_CHECK_STR(bodyP->contentType, "text/a  X-B: b\tc ");
  COR_CHECK_STR(bodyP->url, "http://receiver/a%0D%0AX-B:%20b%09c%7F");
  COR_CHECK_STR(bodyP->text, "a\r\nX-B: b\tc\x7f");                              // the body: as it is
}


//
// The time, ten times as late at each look: what a macro gives is what the text has room for, so it is looked at once
//
static time_t ticking(time_t* tP)
{
  static time_t t = 1;

  t *= 10;
  if (tP != NULL)
    *tP = t;
  return t;
}


COR_TEST(aValueThatChanges)
{
  timeMock = ticking;

  LdNotifyBody* bodyP = render("{ \"url\": \"http://receiver/\", \"qs\": { \"t\": \"${0|now}\" }, \"payload\": \"${0|now} ${0|now}\" }", "a");

  timeMock = NULL;

  char*     endP;
  long long first  = strtoll(bodyP->text, &endP, 10);
  long long second = strtoll(endP, NULL, 10);

  COR_CHECK(strncmp(bodyP->url, "http://receiver/?t=", 19) == 0);
  COR_CHECK_INT(second, 10 * first);
  COR_CHECK_INT(atoll(&bodyP->url[19]), 10 * second);
}


//
// Templates that grow without end: the notification is sent, with nothing for the macros that take too much
//
COR_TEST(templatesThatGrow)
{
  int   size = 10 * 1024 * 1024;
  char* s    = (char*) malloc(size + 1);

  memset(s, 'x', size);
  s[size] = 0;

  LdNotifyBody* bodyP = render("{ \"payload\": \"${s}\" }", s);
  COR_CHECK(strlen(bodyP->text) == (size_t) size);

  bodyP = render("{ \"payload\": \"a${s}${s}\" }", s);                             // over 16 MiB
  COR_CHECK(bodyP->text[0] == 0);

  bodyP = render("{ \"url\": \"http://receiver/\", \"qs\": { \"a\": \"${s}\", \"b\": \"${s}\" }, \"payload\": null }", s);
  COR_CHECK_STR(bodyP->url, "http://receiver/");

  s[1024 * 1024] = 0;
  bodyP = render("{ \"payload\": \"${s}${s}${s}${s}${s}${s}${s}${s}${s}${s}${s}${s}${s}${s}${s}${s}${s}${s}${s}${s}${s}\" }", s);
  COR_CHECK(strlen(bodyP->text) < 16 * 1024 * 1024);

  free(s);
}


//
// chain - a template of n attributes, each made of the one before
//
static char* chain(int n, const char* format)
{
  char* tplP = (char*) malloc(200 * n);
  int   ix   = sprintf(tplP, "{ \"ngsi\": { \"a0\": { \"value\": \"${s}\", \"metadata\": { \"evalPriority\": { \"value\": 1 } } }");

  for (int jx = 1; jx < n; jx++)
  {
    ix += sprintf(&tplP[ix], ", \"a%d\": { \"value\": \"", jx);
    ix += sprintf(&tplP[ix], format, jx - 1, jx - 1, jx - 1, jx - 1);
    ix += sprintf(&tplP[ix], "\", \"metadata\": { \"evalPriority\": { \"value\": %d } } }", jx + 1);
  }
  strcpy(&tplP[ix], " } }");

  return tplP;
}


COR_TEST(attributesThatDouble)
{
  char*         tplP  = chain(60, "${[a%d,a%d,a%d,a%d]}");
  LdNotifyBody* bodyP = render(tplP, "x");

  COR_CHECK(corRest.kallocP->bytesUsed < 100ULL * 1024 * 1024);
  COR_CHECK(corTreeLookup(bodyP->treeP, "data") != NULL);
  free(tplP);
}


COR_TEST(attributesThatNest)
{
  char*         tplP  = chain(300, "${[a%d]}");
  LdNotifyBody* bodyP = render(tplP, "x");

  COR_CHECK(v2DeeperThan(bodyP->treeP, 110) == false);
  COR_CHECK(v2DeeperThan(bodyP->treeP, 90) == true);
  free(tplP);
}


//
// 200000 "${" with no end after a macro: text, and no search through the rest for each
//
COR_TEST(macrosWithoutEnd)
{
  char* tplP = (char*) malloc(400100);
  int   ix   = sprintf(tplP, "{ \"payload\": \"${s}");

  for (int jx = 0; jx < 200000; jx++, ix += 2)
    memcpy(&tplP[ix], "${", 2);
  strcpy(&tplP[ix], "\" }");

  LdNotifyBody* bodyP = render(tplP, "x");

  COR_CHECK_INT(strlen(bodyP->text), 400001);
  COR_CHECK(strncmp(bodyP->text, "x${${", 5) == 0);
  free(tplP);
}
