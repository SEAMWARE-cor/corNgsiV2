#ifndef TEST_UNIT_MOCKS_H_
#define TEST_UNIT_MOCKS_H_

//
// FILE            mocks.h
//
// AUTHOR          Ken Zangelin
//
// Copyright 2026 Seamware
// SPDX-License-Identifier: Apache-2.0
//
// The functions of libc a unit test can replace (corUnitTest.h). One line each: the makefile reads the names here.
//
#include <time.h>                                        // time_t

#include "corBase/corUnitTest.h"                         // COR_MOCK



COR_MOCK(time_t, time, (time_t* tP), (tP))

#endif
