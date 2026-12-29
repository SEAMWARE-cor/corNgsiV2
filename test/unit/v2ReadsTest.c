//
// FILE            v2ReadsTest.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// GET /v2/types, /v2/types/{type} and /v2/entities, when the broker's routine under them fails or gives nothing
//
#include <string.h>                                      // strcmp

#include "corBase/corUnitTest.h"                         // COR_TEST, COR_CHECK*
#include "corNgsild/LdProblem.h"                         // LD_ERROR_*
#include "corNgsild/ldError.h"                           // ldError
#include "corRest/corRest.h"                             // corRest

#include "v2Entities.h"                                  // v2GetEntities
#include "v2Types.h"                                     // v2GetTypes, v2GetType

#include "broker.h"                                      // brokerRequest, brokerRoutine, brokerTree, brokerJson



static void fail(const char* name)
{
  ldError(503, LD_ERROR_INTERNAL_ERROR, "Internal Error", "the database is gone");
}


COR_TEST(theTypesWhenTheDatabaseIsGone)
{
  brokerRoutine = fail;

  brokerRequest(NULL);
  COR_CHECK(v2GetTypes() == true);
  COR_CHECK_INT(corRest.out.httpStatusCode, 503);
  COR_CHECK(corRest.out.responseTree == NULL);

  brokerRequest(NULL);
  corRest.in.uriParamV[0]  = (CorRestKeyValue) { "options", "values" };
  corRest.in.uriParamCount = 1;
  COR_CHECK(v2GetTypes() == true);
  COR_CHECK_INT(corRest.out.httpStatusCode, 503);
  COR_CHECK(corRest.out.responseTree == NULL);

  brokerRequest(NULL);
  corRest.in.wildcard[0] = "Room";
  COR_CHECK(v2GetType() == true);
  COR_CHECK_INT(corRest.out.httpStatusCode, 503);
  COR_CHECK_STR(corRest.out.problemDetail, "the database is gone");
}


static void entitiesGive(const char* name)
{
  corRest.out.responseTree = brokerTree("[ { \"id\": \"urn:a:1\" }, { \"id\": \"urn:a:2\", \"type\": \"T\" } ]");
}

COR_TEST(anEntityWithNoTypeIsOfNoType)
{
  brokerRoutine = entitiesGive;
  brokerRequest(NULL);
  COR_CHECK(v2GetTypes() == true);
  COR_CHECK_STR(brokerJson(corRest.out.responseTree), "[{\"type\":\"T\",\"attrs\":{},\"count\":1}]");
}


static void nothing(const char* name)
{
}

COR_TEST(aQueryWithNoAnswer)
{
  brokerRoutine = nothing;
  brokerRequest(NULL);
  COR_CHECK(v2GetEntities() == true);
  COR_CHECK_INT(corRest.out.httpStatusCode, 200);
  COR_CHECK(corRest.out.responseTree == NULL);
}
