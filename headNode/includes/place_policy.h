#include "../includes/types.h"

typedef struct {
    const cJSON *node;
    int free;
} NodeFree;

int standard_policy(cJSON * node_array, int cpu_num, CPUout * c);
int packed_policy(cJSON * node_array, int cpu_num, CPUout * c);
