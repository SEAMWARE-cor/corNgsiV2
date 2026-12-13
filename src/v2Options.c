//
// FILE            v2Options.c
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                    // bool
#include <stddef.h>                                     // NULL
#include <string.h>                                     // strcmp, strncmp, strchr, strlen

#include "corRest/CorRestState.h"                       // corRest
#include "corNgsild/corNgsild.h"                        // corNgsild
#include "corNgsild/ldError.h"                          // ldError
#include "corNgsild/LdFormat.h"                         // LdFormatSimplified
#include "corNgsild/LdProblem.h"                        // LD_ERROR_BAD_REQUEST_DATA

#include "v2Options.h"                                  // Own interface



// -----------------------------------------------------------------------------
//
// v2OptionV - the NGSIv2 options of the read routes
//
// keyValues, values and unique are the three representations (NGSIv2 "Simplified Entity Representation"); count
// asks for Fiware-Total-Count; noAttrDetail leaves the attribute types out of GET /v2/types (v2Types.c); upsert makes
// POST /v2/entities append to an entity that exists, append is POST /v2/entities/{id}/attrs's strict append and
// overrideMetadata an update's metadata replacing the attribute's (v2EntitiesWrite.c). flowControl is Orion's
// back-pressure on updates under load (a slower answer instead of a queue that grows): taken, and nothing to do - a
// coraine update is answered when written. forcedUpdate makes the request's updates notify as changes whatever they
// changed (alterationType entityChange; corNgsild.forcedUpdate, read by the notifier). skipForwarding is NGSI-LD's
// local=true (corNgsild.local, TS 104 176 § 6.4.11): no Context Source Registration is considered, the operation runs
// on the broker's own entities only. NGSI-LD's options are not NGSIv2's: options never reaches NGSI-LD's parser.
//
static const char* v2OptionV[] = { "keyValues", "values", "unique", "count", "noAttrDetail", "upsert", "append", "overrideMetadata", "flowControl", "forcedUpdate", "skipForwarding", NULL };



// -----------------------------------------------------------------------------
//
// tokenIs - is the token at tokenP (up to a comma or the end) the option?
//
static bool tokenIs(const char* tokenP, const char* option)
{
  int len = strlen(option);

  return (strncmp(tokenP, option, len) == 0) && ((tokenP[len] == 0) || (tokenP[len] == ','));
}



// -----------------------------------------------------------------------------
//
// v2OptionsSet - the URL parameter options of an NGSIv2 route (from its parameter hook)
//
// An option NGSIv2 has not is a 400. keyValues is NGSI-LD's simplified format; values and unique are built from it
// (v2Values.c) and the routines look them up with v2OptionIs.
//
void v2OptionsSet(const char* value)
{
  const char* tokenP = value;

  while ((tokenP != NULL) && (*tokenP != 0))
  {
    int ix;

    for (ix = 0; v2OptionV[ix] != NULL; ix++)
    {
      if (tokenIs(tokenP, v2OptionV[ix]))
        break;
    }

    if (v2OptionV[ix] == NULL)
    {
      ldError(400, LD_ERROR_BAD_REQUEST_DATA, "Invalid value for URI param /options/", "Invalid value for URI param /options/: %s", value);
      return;
    }

    if (ix <= 2)  // keyValues, values, unique: each of them is a simplified entity
      corNgsild.format = LdFormatSimplified;
    else if (strcmp(v2OptionV[ix], "forcedUpdate") == 0)
      corNgsild.forcedUpdate = true;
    else if (strcmp(v2OptionV[ix], "skipForwarding") == 0)
      corNgsild.local = true;

    tokenP = strchr(tokenP, ',');
    if (tokenP != NULL)
      ++tokenP;
  }
}



// -----------------------------------------------------------------------------
//
// v2ParamListHas - is the token one of the comma-separated list of the URL parameter 'param' (?options=count,keyValues)?
//
bool v2ParamListHas(const char* param, const char* token)
{
  for (int ix = 0; ix < corRest.in.uriParamCount; ix++)
  {
    if (strcmp(corRest.in.uriParamV[ix].key, param) != 0)
      continue;

    const char* tokenP = corRest.in.uriParamV[ix].value;

    while ((tokenP != NULL) && (*tokenP != 0))
    {
      if (tokenIs(tokenP, token))
        return true;

      tokenP = strchr(tokenP, ',');
      if (tokenP != NULL)
        ++tokenP;
    }
  }

  return false;
}
