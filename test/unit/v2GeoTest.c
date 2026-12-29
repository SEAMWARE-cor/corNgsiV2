//
// FILE            v2GeoTest.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// v2NumberParse, and NGSIv2's geo values to GeoJSON and back
//
#include <string.h>                                      // strlen, memcpy
#include <stdlib.h>                                      // malloc, free

#include "corBase/corUnitTest.h"                         // COR_TEST, COR_CHECK*
#include "corRest/corRest.h"                             // corRest

#include "v2Geo.h"                                       // v2NumberParse, v2GeoValueToLd, v2GeoValueFromLd

#include "broker.h"                                      // brokerRequest, brokerTree, brokerJson



// numberIs - the text a number (in memory of its exact size: no 0 after it); *jsonP: JSON writes it as it is
static bool numberIs(const char* text, double* valueP, bool* jsonP)
{
  int   len  = strlen(text);
  char* copy = malloc((len == 0) ? 1 : len);

  memcpy(copy, text, len);

  bool is = v2NumberParse(copy, len, valueP, jsonP);

  if (copy != NULL) free(copy);
  return is;
}


COR_TEST(numbers)
{
  static const struct { const char* text; double value; bool json; } caseV[] =
  {
    { "0", 0, true }, { "21", 21, true }, { "-21", -21, true }, { "2.5", 2.5, true }, { "1e3", 1000, true }, { "1E+3", 1000, true }, { "25e-1", 2.5, true }, { "0.5", 0.5, true },
    { "+21", 21, false }, { ".5", 0.5, false }, { "-.5", -0.5, false }, { "5.", 5, false }, { "+5.e1", 50, false }, { "007", 7, false }, { "-0", 0, true }
  };

  for (int ix = 0; ix < (int) (sizeof(caseV) / sizeof(caseV[0])); ix++)
  {
    double value = 77;
    bool   json  = false;

    COR_CHECK_STR(numberIs(caseV[ix].text, &value, &json) ? caseV[ix].text : "no number", caseV[ix].text);
    COR_CHECK(value == caseV[ix].value);
    COR_CHECK_INT(json, caseV[ix].json);
  }
}


COR_TEST(notNumbers)
{
  static const char* textV[] = { "", "+", "-", ".", "-.", "e1", "1e", "1e+", "1ee1", "1.2.3", "--1", "+-1", "nan", "NaN", "inf", "-inf", "infinity", "0x10", "1e999", "-1e999", "1 ", " 1", "1,2", "1a", NULL };

  for (int ix = 0; textV[ix] != NULL; ix++)
  {
    double value;

    COR_CHECK_STR(numberIs(textV[ix], &value, NULL) ? textV[ix] : "no number", "no number");
  }
}


// geoValue - NGSIv2's value of a type as GeoJSON (toLd), or back: the JSON of it, "null" when it is none
static const char* geoValue(const char* v2Type, const char* json, bool toLd)
{
  CorNode* valueP = brokerTree(json);

  return brokerJson((toLd == true) ? v2GeoValueToLd(v2Type, valueP, corRest.kallocP) : v2GeoValueFromLd(v2Type, valueP, corRest.kallocP));
}

typedef struct Case { const char* type; const char* json; const char* expected; } Case;


COR_TEST(toGeoJson)
{
  static const Case caseV[] =
  {
    { "geo:point",   "[ \"40, -3\" ]",                                  "null" },
    { "geo:line",    "[ \"40, -3\", \"41, -4\" ]",                      "{\"type\":\"LineString\",\"coordinates\":[[-3,40],[-4,41]]}" },
    { "geo:line",    "[ \"40, -3\" ]",                                  "null" },
    { "geo:line",    "[ \"40, -3\", 7 ]",                               "null" },
    { "geo:line",    "{ \"a\": 1 }",                                    "null" },
    { "geo:polygon", "[ \"0, 0\", \"0, 1\", \"1, 1\" ]",                "{\"type\":\"Polygon\",\"coordinates\":[[[0,0],[1,0],[1,1],[0,0]]]}" },
    { "geo:polygon", "[ \"0, 0\", \"0, 1\" ]",                          "null" },
    { "geo:box",     "[ \"1, 1\", \"0, 0\" ]",                          "{\"type\":\"Polygon\",\"coordinates\":[[[0,0],[1,0],[1,1],[0,1],[0,0]]]}" },
    { "geo:box",     "[ \"1, 1\" ]",                                    "null" },
    { "geo:circle",  "[ \"1, 1\", \"0, 0\" ]",                          "null" }
  };

  brokerRequest(NULL);

  for (int ix = 0; ix < (int) (sizeof(caseV) / sizeof(caseV[0])); ix++)
    COR_CHECK_STR(geoValue(caseV[ix].type, caseV[ix].json, true), caseV[ix].expected);
}


COR_TEST(fromGeoJson)
{
  static const Case caseV[] =
  {
    { "geo:point",   "{ \"type\": \"Point\", \"coordinates\": [ -3, 40.5 ] }",                                          "\"40.5, -3\"" },
    { "geo:point",   "{ \"type\": \"Point\", \"coordinates\": [ -3 ] }",                                                "null" },
    { "geo:point",   "{ \"type\": \"Point\", \"coordinates\": [ \"-3\", 40 ] }",                                        "null" },
    { "geo:point",   "{ \"type\": \"Point\", \"coordinates\": 3 }",                                                     "null" },
    { "geo:point",   "{ \"type\": \"LineString\", \"coordinates\": [ [ -3, 40 ], [ -4, 41 ] ] }",                       "null" },
    { "geo:point",   "{ \"coordinates\": [ -3, 40 ] }",                                                                 "null" },
    { "geo:point",   "\"40, -3\"",                                                                                      "null" },
    { "geo:line",    "{ \"type\": \"LineString\", \"coordinates\": [ [ -3, 40 ], [ -4, 41 ] ] }",                       "[\"40, -3\",\"41, -4\"]" },
    { "geo:line",    "{ \"type\": \"LineString\", \"coordinates\": [ [ -3, 40 ], 7 ] }",                                "null" },
    { "geo:line",    "{ \"type\": \"Point\", \"coordinates\": [ -3, 40 ] }",                                            "null" },
    { "geo:polygon", "{ \"type\": \"Polygon\", \"coordinates\": [] }",                                                  "null" },
    { "geo:polygon", "{ \"type\": \"Polygon\", \"coordinates\": [ 7 ] }",                                               "null" },
    { "geo:polygon", "{ \"type\": \"Polygon\", \"coordinates\": [ [ [ 0, 0 ], [ 1, 0 ], [ 1, 1 ], [ 0, 0 ] ] ] }",      "[\"0, 0\",\"0, 1\",\"1, 1\",\"0, 0\"]" },
    { "geo:box",     "{ \"type\": \"Polygon\", \"coordinates\": [ [ [ 0, 0 ], [ 1, 0 ], [ 1, 2 ], [ 0, 2 ], [ 0, 0 ] ] ] }", "[\"0, 0\",\"2, 1\"]" }
  };

  brokerRequest(NULL);

  for (int ix = 0; ix < (int) (sizeof(caseV) / sizeof(caseV[0])); ix++)
    COR_CHECK_STR(geoValue(caseV[ix].type, caseV[ix].json, false), caseV[ix].expected);

  COR_CHECK(v2GeoValueFromLd("geo:point", NULL, corRest.kallocP) == NULL);
}


//
// A georel of many modifiers, each longer in NGSI-LD: its text has room for them all
//
COR_TEST(aGeorelOfManyModifiers)
{
  static const char one[]    = ";maxDistance:1";
  int               n        = 200000;
  char*             georel   = (char*) malloc(4 + n * (sizeof(one) - 1) + 1);
  const char*       ldGeorel = NULL;
  const char*       ldGeometry;
  char*             ldCoordinates;

  memcpy(georel, "near", 4);
  for (int ix = 0; ix < n; ix++)
    memcpy(&georel[4 + ix * (sizeof(one) - 1)], one, sizeof(one));

  brokerRequest(NULL);
  COR_CHECK(v2GeoToLd(georel, "point", "1,2", &ldGeorel, &ldGeometry, &ldCoordinates) == true);
  COR_CHECK_INT(strlen(ldGeorel), 4 + n * sizeof(one));
  COR_CHECK_STR(&ldGeorel[strlen(ldGeorel) - 15], ";maxDistance==1");
  free(georel);
}
