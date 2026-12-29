//
// FILE            v2ProblemTest.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// v2ProblemRender: an HTTP status, and NGSIv2's error body
//
#include <stdio.h>                                       // snprintf
#include <string.h>                                      // strstr

#include "corBase/corUnitTest.h"                         // COR_TEST, COR_CHECK*
#include "corRest/corRest.h"                             // corRest

#include "v2Problem.h"                                   // v2ProblemRender

#include "broker.h"                                      // brokerRequest, brokerJson



static const char* problem(int status, const char* type, const char* title, const char* detail)
{
  brokerRequest(NULL);

  corRest.out.httpStatusCode = status;
  corRest.out.problemType    = type;
  corRest.out.problemTitle   = title;
  snprintf(corRest.out.problemDetail, sizeof(corRest.out.problemDetail), "%s", detail);

  v2ProblemRender();

  return brokerJson(corRest.out.responseTree);
}


COR_TEST(theErrorOfAStatus)
{
  static const struct { int status; const char* error; } caseV[] =
  {
    { 400, "BadRequest" },   { 404, "NotFound" },                { 405, "MethodNotAllowed" },      { 406, "NotAcceptable" },        { 409, "TooManyResults" },
    { 411, "ContentLengthRequired" }, { 413, "RequestEntityTooLarge" }, { 415, "UnsupportedMediaType" }, { 422, "Unprocessable" }, { 501, "NotImplemented" },
    { 503, "NoResourcesAvailable" },  { 403, "BadRequest" },     { 499, "BadRequest" },            { 500, "InternalServerError" },  { 504, "InternalServerError" }
  };

  for (int ix = 0; ix < (int) (sizeof(caseV) / sizeof(caseV[0])); ix++)
  {
    char expected[128];

    snprintf(expected, sizeof(expected), "{\"error\":\"%s\",\"description\":\"d\"}", caseV[ix].error);
    COR_CHECK_STR(problem(caseV[ix].status, "x", "t", "d"), expected);
  }
}


COR_TEST(theDescription)
{
  COR_CHECK_STR(problem(400, "x", "the title", "the detail"), "{\"error\":\"BadRequest\",\"description\":\"the detail\"}");
  COR_CHECK_STR(problem(400, "x", "the title", ""),           "{\"error\":\"BadRequest\",\"description\":\"the title\"}");
  COR_CHECK_STR(problem(400, NULL, NULL, ""),                 "{\"error\":\"BadRequest\"}");
}


COR_TEST(partialUpdate)
{
  COR_CHECK_STR(problem(422, "PartialUpdate", "t", "d"), "{\"error\":\"PartialUpdate\",\"description\":\"d\"}");
}
