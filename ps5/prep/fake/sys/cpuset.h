/* (Linux stand-in for FreeBSD's sys/cpuset.h: the PS5 renderer built for preparing shaders on a PC) */
#pragma once
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <sched.h>
typedef cpu_set_t cpuset_t;
