//
// FILE            v2EntryPoint.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// GET /v2 - NGSIv2's entry point: the URLs of its resources. And /v2/registrations: NGSIv2's registrations are not
// served - NGSI-LD's serve the NGSIv2 routes (doc/decisions.md, "Registrations and federation").
//
#include <stdbool.h>                                     // bool

#include "corTree/CorNode.h"                             // CorNode
#include "corTree/corTreeBuilder.h"                      // corTreeObject, corTreeString, corTreeChildAdd
#include "corRest/corRest.h"                             // corRest

#include "corNgsild/corNgsild.h"                         // corNgsild
#include "corNgsild/ldError.h"                           // ldError
#include "corNgsild/LdProblem.h"                         // LD_ERROR_*

#include "v2Q.h"                                        // v2FeaturesCheck
#include "v2EntryPoint.h"                               // Own interface



// -----------------------------------------------------------------------------
//
// v2GetEntryPoint - GET /v2
//
// The four members Orion's API has as mandatory, registrations_url too: that resource answers 501, pointing to NGSI-LD's.
//
bool v2GetEntryPoint(void)
{
  if (v2FeaturesCheck() == false)
    return true;

  CorNode* rootP = corTreeObject(corRest.kallocP, NULL);

  corTreeChildAdd(rootP, corTreeString(corRest.kallocP, "entities_url",      "/v2/entities"));
  corTreeChildAdd(rootP, corTreeString(corRest.kallocP, "types_url",         "/v2/types"));
  corTreeChildAdd(rootP, corTreeString(corRest.kallocP, "subscriptions_url", "/v2/subscriptions"));
  corTreeChildAdd(rootP, corTreeString(corRest.kallocP, "registrations_url", "/v2/registrations"));

  corRest.out.httpStatusCode = 200;
  corRest.out.responseTree   = rootP;
  corNgsild.rawResponse      = true;

  return true;
}



// -----------------------------------------------------------------------------
//
// v2Registrations - /v2/registrations and /v2/registrations/{registrationId}, every verb: 501
//
bool v2Registrations(void)
{
  ldError(501, LD_ERROR_OP_NOT_SUPPORTED, "Not Implemented", "%s",
          "NGSIv2 registrations are not served: NGSI-LD's (/ngsi-ld/v1/csourceRegistrations) serve the NGSIv2 routes");
  return true;
}
