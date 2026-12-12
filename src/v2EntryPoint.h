#ifndef SRC_V2_ENTRY_POINT_H_
#define SRC_V2_ENTRY_POINT_H_

//
// FILE            v2EntryPoint.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
#include <stdbool.h>                                     // bool



// -----------------------------------------------------------------------------
//
// v2GetEntryPoint - GET /v2
//
extern bool v2GetEntryPoint(void);



// -----------------------------------------------------------------------------
//
// v2Registrations - /v2/registrations[/{registrationId}], every verb: 501
//
extern bool v2Registrations(void);

#endif  // SRC_V2_ENTRY_POINT_H_
