//
// FILE            v2Problem.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stddef.h>                                     // NULL

#include "corTree/CorNode.h"                            // CorNode
#include "corTree/corTreeBuilder.h"                     // corTreeObject, corTreeString, corTreeChildAdd
#include "corRest/CorRestState.h"                       // corRest

#include "v2Problem.h"                                  // Own interface



// -----------------------------------------------------------------------------
//
// v2ErrorName - the NGSIv2 "error" of an HTTP status
//
static const char* v2ErrorName(int status)
{
  switch (status)
  {
  case 400: return "BadRequest";
  case 404: return "NotFound";
  case 405: return "MethodNotAllowed";
  case 406: return "NotAcceptable";
  case 409: return "TooManyResults";
  case 411: return "ContentLengthRequired";
  case 413: return "RequestEntityTooLarge";
  case 415: return "UnsupportedMediaType";
  case 422: return "Unprocessable";
  case 501: return "NotImplemented";
  case 503: return "NoResourcesAvailable";
  }

  return (status >= 500) ? "InternalServerError" : "BadRequest";
}



// -----------------------------------------------------------------------------
//
// v2ProblemRender - the error body of an NGSIv2 route
//
// corRest calls it for an error on these routes, also one raised before the routine (an unknown URL parameter,
// a non-URI entity id, an Accept it cannot serve). The description is the problem's detail, or its title when
// there is no detail.
//
void v2ProblemRender(void)
{
  const char* description = (corRest.out.problemDetail[0] != 0) ? corRest.out.problemDetail : corRest.out.problemTitle;
  CorNode*    errorP      = corTreeObject(corRest.kallocP, NULL);

  corTreeChildAdd(errorP, corTreeString(corRest.kallocP, "error", v2ErrorName(corRest.out.httpStatusCode)));

  if (description != NULL)
    corTreeChildAdd(errorP, corTreeString(corRest.kallocP, "description", description));

  corRest.out.responseTree = errorP;
}
