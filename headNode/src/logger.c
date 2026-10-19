#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <string.h>
#include <limits.h>
#include <ctype.h>

#include "../includes/utils.h"
#include "../includes/logger.h"

static pthread_mutex_t log_mutex = PTHREAD_MUTEX_INITIALIZER;

char * enum_to_string(LOG_TYPE log) {
    switch(log) {
        case ERROR:
            return "ERROR";
        case DEBUG:
            return "DEBUG";
        case INFO:
            return "INFO";
        case WARN:
            return "WARN";
        default:
            return "UNKNOWN";
    }
}

int log_message(const char * text, LOG_TYPE log) {
    if (text == NULL) {
        return -1;
    }

    const ConfigInfo *config = get_config_info();
    if (config == NULL) {
        return -1;
    }

    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/", config->log_dir);
    
	time_t now = time(NULL);
    struct tm tm_buf;
    char ts[32];
    localtime_r(&now, &tm_buf);
    strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &tm_buf);

	pthread_mutex_lock(&log_mutex);

    FILE * file = fopen(path, "a");
    if (file == NULL) {
        pthread_mutex_unlock(&log_mutex);
        perror("Error opening logging file");
        return -1;
    }
	fprintf(file, "[%s] [%s] %s\n", ts, enum_to_string(log), text);
    fclose(file);

    pthread_mutex_unlock(&log_mutex);

    return 0;
}
