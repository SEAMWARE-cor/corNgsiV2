#ifndef V2_OPTIONS_H_
#define V2_OPTIONS_H_

//
// FILE            v2Options.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                    // bool



extern void v2OptionsSet(const char* value);
extern bool v2ParamListHas(const char* param, const char* token);



// -----------------------------------------------------------------------------
//
// v2OptionIs - is the option one of the request's options (?options=count,keyValues)?
//
#define v2OptionIs(option)  v2ParamListHas("options", option)

#endif  // V2_OPTIONS_H_
