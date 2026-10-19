#ifndef logger_h_INCLUDED
#define logger_h_INCLUDED

#include <stdio.h>

typedef enum {
    ERROR,
    INFO,
    DEBUG,
    WARN
} LOG_TYPE;

int log_message(const char * text, LOG_TYPE log);

#endif // logger_h_INCLUDED
