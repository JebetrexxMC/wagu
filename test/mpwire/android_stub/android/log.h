#pragma once
#include <cstdio>
enum { ANDROID_LOG_INFO=4, ANDROID_LOG_WARN=5, ANDROID_LOG_ERROR=6, ANDROID_LOG_DEBUG=3 };
#define __android_log_print(p,t,...) (fprintf(stderr,__VA_ARGS__),fputc('\n',stderr),0)
