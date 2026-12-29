//
// FILE            v2NotifyTest.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// v2NotifyCustomCheck: what is wrong with a custom notification's template - NULL: nothing
//
#include "corBase/corUnitTest.h"                         // COR_TEST, COR_CHECK*

#include "v2Notify.h"                                    // v2NotifyCustomCheck, v2SubIdOf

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
