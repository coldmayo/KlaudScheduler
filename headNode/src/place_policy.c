#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <unistd.h>
#include <pwd.h>
#include "cJSON.h"
#include <stdbool.h>
#include <string.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <spawn.h>
#include <errno.h>
#include <float.h>
#include <limits.h>

#include "../includes/place_policy.h"
#include "../includes/utils.h"
#include "../includes/logger.h"


int standard_policy(cJSON * node_array, int cpu_num, CPUout * c) {
    int found = 0;
    cJSON * node;
    cJSON_ArrayForEach(node, node_array) {
        const cJSON *host = cJSON_GetObjectItem(node, "hostname");
        const cJSON *cpus = cJSON_GetObjectItem(node, "cpus");
        if (!cJSON_IsString(host) || !cJSON_IsArray(cpus)) continue;

        // Skip the whole node if its hostname won't fit
        if (strlen(host->valuestring) >= MAX_HOSTS) continue;

        cJSON *item;
        cJSON_ArrayForEach(item, cpus) {
            const cJSON *core = cJSON_GetObjectItem(item, "core #");
            const cJSON *status = cJSON_GetObjectItem(item, "avail");
            if (!cJSON_IsString(core) || !cJSON_IsString(status)) continue;
            if (strcmp(status->valuestring, "FREE") != 0) continue;

            memcpy(c->hosts[found], host->valuestring, strlen(host->valuestring) + 1);
            c->cpu_cores[found] = atoi(core->valuestring);
            if (++found >= cpu_num) return found;
        }
    }

    return found;
}

static int count_free(const cJSON *cpus) {
    int n = 0;
    const cJSON *item;
    cJSON_ArrayForEach(item, cpus) {
        const cJSON *status = cJSON_GetObjectItem(item, "avail");
        if (cJSON_IsString(status) && strcmp(status->valuestring, "FREE") == 0) n++;
    }
    return n;
}

static int take_from_node(const cJSON *node, int cpu_num, int found, CPUout *c) {
    const cJSON *host = cJSON_GetObjectItem(node, "hostname");
    const cJSON *cpus = cJSON_GetObjectItem(node, "cpus");
    const cJSON *item;
    cJSON_ArrayForEach(item, cpus) {
        if (found >= cpu_num) break;
        const cJSON *core = cJSON_GetObjectItem(item, "core #");
        const cJSON *status = cJSON_GetObjectItem(item, "avail");
        if (!cJSON_IsString(core) || !cJSON_IsString(status)) continue;
        if (strcmp(status->valuestring, "FREE") != 0) continue;

        memcpy(c->hosts[found], host->valuestring, strlen(host->valuestring) + 1);
        c->cpu_cores[found] = atoi(core->valuestring);
        found++;
    }
    return found;
}

static int cmp_free_desc(const void *a, const void *b) {
    return ((const NodeFree *)b)->free - ((const NodeFree *)a)->free;
}

int packed_policy(cJSON * node_array, int cpu_num, CPUout * c) {
    int found = 0;
    cJSON * node;

    int n = cJSON_GetArraySize(node_array);
    int m = 0;
    int best = -1;
    NodeFree *nf = malloc((n > 0 ? n : 1) * sizeof *nf);
    if (!nf) return 0;

    cJSON_ArrayForEach(node, node_array) {
        const cJSON *host = cJSON_GetObjectItem(node, "hostname");
        const cJSON *cpus = cJSON_GetObjectItem(node, "cpus");
        if (!cJSON_IsString(host) || !cJSON_IsArray(cpus)) continue;
        if (strlen(host->valuestring) >= MAX_HOSTS) continue;

        int f = count_free(cpus);
        if (f == 0) continue;
        nf[m].node = node;
        nf[m].free = f;
        if (f >= cpu_num && (best < 0 || f < nf[best].free)) best = m;
        m++;
    }

    if (best >= 0) {
        found = take_from_node(nf[best].node, cpu_num, 0, c);
    } else {
        qsort(nf, m, sizeof *nf, cmp_free_desc);
        for (int i = 0; i < m && found < cpu_num; i++) {
            found = take_from_node(nf[i].node, cpu_num, found, c);
        }
    }

    free(nf);
    return found;
}
