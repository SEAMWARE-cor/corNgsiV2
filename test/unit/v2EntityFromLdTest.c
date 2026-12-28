//
// FILE            v2EntityFromLdTest.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// NGSI-LD's attributes as NGSIv2's: what no request can store, but a database can hold
//
#include "corBase/corUnitTest.h"                         // COR_TEST, COR_CHECK*
#include "corRest/corRest.h"                             // corRest

#include "v2Builtins.h"                                  // V2Projection
#include "v2EntityFromLd.h"                              // v2EntityFromLd, v2TypeOf

#include "broker.h"                                      // brokerRequest, brokerTree, brokerJson



static const char* fromLd(const char* json, bool keyValues, bool previousValue)
{
  brokerRequest(NULL);

  CorNode*     entityP    = brokerTree(json);
  V2Projection projection = { .mdAll = true, .mdPreviousValue = previousValue };

  v2EntityFromLd(entityP, keyValues, &projection, corRest.kallocP);
  return brokerJson(entityP);
}


COR_TEST(theTypes)
{
  static const struct { const char* ldType; const char* valueName; const char* json; const char* v2Type; } caseV[] =
  {
    { "Property", "value", "1", "Number" },                { "Property", "value", "1.5", "Number" },         { "Property", "value", "\"a\"", "Text" },
    { "Property", "value", "true", "Boolean" },            { "Property", "value", "null", "None" },          { "Property", "value", "[ 1 ]", "StructuredValue" },
    { "JsonProperty", "json", "{ \"a\": 1 }", "StructuredValue" }, { "GeoProperty", "value", "{}", "geo:json" }, { "ListRelationship", "objectList", "[]", "Relationship" },
    { "Relationship", "object", "\"urn:a:b\"", "Relationship" },   { "LanguageProperty", "languageMap", "{}", "LanguageProperty" },
    { "TemporalProperty", "dateTimeValue", "\"x\"", "DateTime" },  { "TemporalProperty", "dateValue", "\"x\"", "Date" }, { "TemporalProperty", "timeValue", "\"x\"", "Time" },
    { "TemporalProperty", "value", "\"x\"", "TemporalProperty" }
  };

  brokerRequest(NULL);

  for (int ix = 0; ix < (int) (sizeof(caseV) / sizeof(caseV[0])); ix++)
  {
    CorNode* valueP = brokerTree(caseV[ix].json);

    valueP->name = (char*) caseV[ix].valueName;
    COR_CHECK_STR(v2TypeOf(caseV[ix].ldType, valueP), caseV[ix].v2Type);
  }

  COR_CHECK_STR(v2TypeOf("Property", NULL),         "None");
  COR_CHECK_STR(v2TypeOf("TemporalProperty", NULL), "TemporalProperty");
}


COR_TEST(anAttributeWithNoValue)
{
  COR_CHECK_STR(fromLd("{ \"id\": \"urn:a:b\", \"type\": \"T\", \"a\": { \"type\": \"Property\" } }", false, false),
                "{\"id\":\"urn:a:b\",\"type\":\"T\",\"a\":{\"type\":\"None\",\"value\":null,\"metadata\":{}}}");
}


COR_TEST(aTypedValue)
{
  COR_CHECK_STR(fromLd("{ \"id\": \"urn:a:b\", \"type\": \"T\", \"a\": { \"type\": \"Property\", \"value\": { \"@type\": \"DateTime\", \"@value\": \"2026-01-01T00:00:00Z\" } } }", false, false),
                "{\"id\":\"urn:a:b\",\"type\":\"T\",\"a\":{\"type\":\"DateTime\",\"value\":\"2026-01-01T00:00:00Z\",\"metadata\":{}}}");
  COR_CHECK_STR(fromLd("{ \"id\": \"urn:a:b\", \"type\": \"T\", \"a\": { \"type\": \"Property\", \"value\": { \"@type\": \"Length\", \"@value\": \"5\" } } }", true, false),
                "{\"id\":\"urn:a:b\",\"type\":\"T\",\"a\":{\"@type\":\"Length\",\"@value\":\"5\"}}");
}


COR_TEST(previousValueWithAType)
{
  COR_CHECK_STR(fromLd("{ \"id\": \"urn:a:b\", \"type\": \"T\", \"a\": { \"type\": \"Property\", \"value\": 2, \"valueType\": \"Celsius\", \"previousValue\": 1 } }", false, true),
                "{\"id\":\"urn:a:b\",\"type\":\"T\",\"a\":{\"type\":\"Celsius\",\"value\":2,\"metadata\":{\"previousValue\":{\"type\":\"Celsius\",\"value\":1}}}}");
}


COR_TEST(builtinTimes)
{
  brokerRequest(NULL);

  CorNode*     entityP    = brokerTree("{ \"id\": \"urn:a:b\", \"type\": \"T\", \"createdAt\": \"2026-01-01T00:00:00Z\", \"modifiedAt\": \"2026-01-01\", \"expiresAt\": 7 }");
  V2Projection projection = { .dateCreated = true, .dateModified = true, .dateExpires = true };

  v2EntityFromLd(entityP, true, &projection, corRest.kallocP);
  COR_CHECK_STR(brokerJson(entityP), "{\"id\":\"urn:a:b\",\"type\":\"T\",\"dateCreated\":\"2026-01-01T00:00:00.000Z\",\"dateModified\":\"2026-01-01\",\"dateExpires\":7}");
}


COR_TEST(noEntity)
{
  brokerRequest(NULL);

  V2Projection projection = { .mdAll = true };
  CorNode*     arrayP     = brokerTree("[ 1 ]");

  v2EntityFromLd(NULL, false, &projection, corRest.kallocP);
  v2EntityFromLd(arrayP, false, &projection, corRest.kallocP);
  COR_CHECK_STR(brokerJson(arrayP), "[1]");
}
