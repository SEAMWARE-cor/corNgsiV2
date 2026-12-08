#ifndef V2_Q_H_
#define V2_Q_H_

//
// FILE            v2Q.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                    // bool



// -----------------------------------------------------------------------------
//
// v2FeatureOn - is the NGSI-LD version of 'feature' asked for, in the request header NGSILD-Features?
//
extern bool v2FeatureOn(const char* feature);



// -----------------------------------------------------------------------------
//
// v2FeaturesCheck - every name in NGSILD-Features is a known feature; false: the 400 is set
//
extern bool v2FeaturesCheck(void);



// -----------------------------------------------------------------------------
//
// v2ParamHook - the URL-parameter hook of the NGSIv2 query route: keeps NGSIv2's q and mq from NGSI-LD's parser
//
extern void v2ParamHook(const char* name, const char* value);



// -----------------------------------------------------------------------------
//
// v2QSet - the query's q: NGSIv2's q and mq translated to NGSI-LD's, or NGSI-LD's q (NGSILD-Features: q)
//
// false: the 400 is set
//
extern bool v2QSet(void);

#endif  // V2_Q_H_
