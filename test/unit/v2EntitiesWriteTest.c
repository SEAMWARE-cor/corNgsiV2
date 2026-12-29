//
// FILE            v2EntitiesWriteTest.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The NGSIv2 writes when the broker's routine under them fails, and entities stored in a form no request gives
//
#include <stdio.h>                                       // snprintf
#include <string.h>                                      // strcmp

#include "corBase/corUnitTest.h"                         // COR_TEST, COR_CHECK*
#include "corNgsild/corNgsild.h"                         // corNgsild
#include "corNgsild/LdProblem.h"                         // LD_ERROR_*
#include "corNgsild/ldError.h"                           // ldError
#include "corRest/corRest.h"                             // corRest

#include "v2EntitiesWrite.h"                             // v2PostOpUpdate, v2PatchEntityAttrs, ...

#include "broker.h"                                      // brokerRequest, brokerRoutine, brokerTree, brokerJson



static const char* failing;          // the routine that fails, with failStatus
static int         failStatus;
static const char* batchResult;      // what the batch routines answer
static const char* stored;           // the entity in the database
static const char* written;          // the attributes Append Entity Attributes would write, "-": the hook said no
static char        called[256];      // the routines called


static void routine(const char* name)
{
  snprintf(&called[strlen(called)], sizeof(called) - strlen(called), "%s ", name);

  if ((failing != NULL) && (strcmp(name, failing) == 0))
  {
    ldError(failStatus, LD_ERROR_INTERNAL_ERROR, "Internal Error", "the database is gone");
    return;
  }

  if (strncmp(name, "postEntityBatch", 15) == 0)
  {
    corRest.out.httpStatusCode = 400;
    corRest.out.responseTree   = brokerTree(batchResult);
  }
  else if (strcmp(name, "getEntity") == 0)
    corRest.out.responseTree = brokerTree(stored);
  else if (strcmp(name, "postEntityAttrs") == 0)
  {
    bool go = corNgsild.attrsAppendHook(corNgsild.attrsAppendHookCtx, brokerTree(stored), corRest.in.requestTree);

    written = (go == true) ? brokerJson(corRest.in.requestTree) : "-";
  }
}


static void request(const char* json)
{
  called[0]     = 0;
  brokerRoutine = routine;
  brokerRequest(json);
  corRest.in.wildcard[0] = "urn:a:b";
}


#define UPDATE(action, entity)  "{ \"actionType\": \"" action "\", \"entities\": [ " entity " ] }"

COR_TEST(aValueThatIsNotThere)
{
  request(NULL);
  corRest.in.wildcard[1] = "a";
  COR_CHECK(v2PutEntityAttrValue() == true);
  COR_CHECK_INT(corRest.out.httpStatusCode, 400);
  COR_CHECK_STR(corRest.out.problemDetail, "the value is missing");
  COR_CHECK_STR(called, "");
}


COR_TEST(aBatchThatFails)
{
  failStatus = 503;

  failing = "postEntityBatchUpdate";
  request(UPDATE("update", "{ \"id\": \"urn:a:b\", \"type\": \"T\", \"a\": { \"value\": 1 } }"));
  COR_CHECK(v2PostOpUpdate() == true);
  COR_CHECK_INT(corRest.out.httpStatusCode, 503);
  COR_CHECK_STR(corRest.out.problemDetail, "the database is gone");

  failing = "postEntityBatchUpsert";
  request(UPDATE("append", "{ \"id\": \"urn:a:b\", \"type\": \"T\", \"a\": { \"value\": 1 } }"));
  COR_CHECK(v2PostOpUpdate() == true);
  COR_CHECK_INT(corRest.out.httpStatusCode, 503);
}


COR_TEST(anEntityTheStoreRefuses)
{
  static const struct { const char* result; int status; const char* detail; } caseV[] =
  {
    { "{ \"success\": [], \"errors\": [ { \"entityId\": \"urn:a:b\", \"error\": { \"status\": 400, \"detail\": \"no polygon\" } } ] }", 400, "no polygon" },
    { "{ \"success\": [], \"errors\": [ { \"entityId\": \"urn:a:b\", \"error\": { \"detail\": \"it failed\" } } ] }",                      500, "it failed" },
    { "{ \"success\": [], \"errors\": [ { \"entityId\": \"urn:a:b\", \"error\": { \"status\": 500, \"detail\": 7 } } ] }",                500, "error" },
    { "{ \"success\": [], \"errors\": [ { \"entityId\": \"urn:a:b\" } ] }",                                                              500, "error" }
  };

  for (int ix = 0; ix < (int) (sizeof(caseV) / sizeof(caseV[0])); ix++)
  {
    batchResult = caseV[ix].result;
    request(UPDATE("append", "{ \"id\": \"urn:a:b\", \"type\": \"T\", \"a\": { \"value\": 1 } }"));

    COR_CHECK(v2PostOpUpdate() == true);
    COR_CHECK_INT(corRest.out.httpStatusCode, caseV[ix].status);
    COR_CHECK_STR(corRest.out.problemDetail, caseV[ix].detail);
    COR_CHECK(corRest.out.responseTree == NULL);          // not NGSI-LD's batch result
  }
}


COR_TEST(oneByOneTheFirstFails)
{
  // the same entity twice: each entity a write of its own
  failing    = "postEntities";
  failStatus = 503;
  request(UPDATE("append", "{ \"id\": \"urn:a:b\", \"type\": \"T\", \"a\": { \"value\": 1 } }, { \"id\": \"urn:a:b\", \"type\": \"T\", \"a\": { \"value\": 2 } }"));

  COR_CHECK(v2PostOpUpdate() == true);
  COR_CHECK_INT(corRest.out.httpStatusCode, 503);
  COR_CHECK_STR(corRest.out.problemDetail, "the database is gone");
}


COR_TEST(anAttributeThatCannotBeDeleted)
{
  failing    = "deleteEntityAttr";
  failStatus = 503;
  stored     = "{ \"id\": \"urn:a:b\", \"type\": \"T\", \"https://uri.etsi.org/ngsi-ld/default-context/a\": { \"type\": \"Property\", \"value\": 1 } }";
  request(UPDATE("delete", "{ \"id\": \"urn:a:b\", \"type\": \"T\", \"a\": {} }"));

  COR_CHECK(v2PostOpUpdate() == true);
  COR_CHECK_STR(called, "getEntity deleteEntityAttr ");
  COR_CHECK_INT(corRest.out.httpStatusCode, 503);
}


COR_TEST(theTimesOfAKeptMetadataOnceEach)
{
  stored = "{ \"id\": \"urn:a:b\", \"type\": \"T\", \"https://uri.etsi.org/ngsi-ld/default-context/a\": { \"@none\": { \"type\": \"Property\", \"value\": 1, "
           "\"https://uri.etsi.org/ngsi-ld/default-context/m\": { \"type\": \"Property\", \"value\": 5, "
           "\"createdAt\": \"1970-01-01T00:00:01Z\", \"modifiedAt\": 2000000000, \"createdAt\": 3000000000, \"modifiedAt\": 4000000000 } } } }";
  request("{ \"a\": { \"value\": 2 } }");

  COR_CHECK(v2PatchEntityAttrs() == true);
  COR_CHECK_STR(written, "{\"https://uri.etsi.org/ngsi-ld/default-context/a\":{\"type\":\"Property\",\"value\":2,"
                         "\"https://uri.etsi.org/ngsi-ld/default-context/m\":{\"type\":\"Property\",\"value\":5,\"createdAt\":1000000000,\"modifiedAt\":2000000000}}}");
}


static bool strangerWritten = true;

static void batchOfAnother(const char* name)
{
  if (strcmp(name, "postEntityBatchUpdate") != 0)
    return;

  CorNode* fragP = brokerTree("{ \"id\": \"urn:a:other\", \"https://uri.etsi.org/ngsi-ld/default-context/a\": { \"type\": \"Property\", \"value\": 1 } }");

  strangerWritten = corNgsild.attrsAppendHook(corNgsild.attrsAppendHookCtx, brokerTree("{ \"id\": \"urn:a:other\", \"type\": \"T\" }"), fragP);
}

COR_TEST(anEntityThatIsNotOfTheRequest)
{
  brokerRequest(UPDATE("update", "{ \"id\": \"urn:a:b\", \"type\": \"T\", \"a\": { \"value\": 1 } }"));
  brokerRoutine = batchOfAnother;

  COR_CHECK(v2PostOpUpdate() == true);
  COR_CHECK(strangerWritten == false);
  COR_CHECK_INT(corRest.out.httpStatusCode, 404);
  COR_CHECK_STR(brokerJson(corRest.out.responseTree), "{\"error\":\"NotFound\",\"description\":\"do not exist: urn:a:b/T - [entity itself]\"}");
}
