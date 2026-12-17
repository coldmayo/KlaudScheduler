#ifndef types_h_INCLUDED
#define types_h_INCLUDED

#include "../src/cJSON.h"
#include <time.h>
#include <stdbool.h>

#define BUFFER_MAX 1024
#define MAX_CORES 256
#define MAX_NODES 100
#define MAX_HOSTS 64
#define MAX_COMMS 64
#define MAX_CPUS 64

typedef enum {
    JOB_OK,
    JOB_FAILED,
    JOB_KILLED,
    JOB_SPAWN_FAILED,
    JOB_NONE
} JOB_RESULT;

typedef struct {
    int num_nodes;
    int core_nums[MAX_CORES];
    bool core_in_use[MAX_CORES];
} CLUSTERINFO;

typedef struct {
	int num_nodes;
	int cores[MAX_NODES][MAX_CORES];
	int cores_in_use[MAX_NODES][MAX_CORES];
	int tot_core[MAX_NODES];
	int RAM[MAX_NODES];
} HEALTH;

typedef struct {
	int cpu_cores[MAX_CORES];
	char hosts[MAX_CPUS][MAX_HOSTS];
	int num_hosts;
	bool free;
} CPUout;

typedef struct {
	cJSON * job;
	CPUout c;
	time_t start;
} EXECUTE;

typedef struct {
    int cores;
    char commands[MAX_COMMS][BUFFER_MAX];
    int num_commands;
    char command[BUFFER_MAX];
    char outfile[BUFFER_MAX];
    time_t max_time;
} E_Job;

typedef struct {
	float cpuUse;
	int num_cores;
	float coreUse[MAX_CORES];
	float ram_usage;
} NODEINFO;

typedef struct {
    int count;
    int cores[MAX_CORES];
} ResourceInfo;

typedef struct {
	char priority_type[BUFFER_MAX];
	char policy_type[BUFFER_MAX];
	bool lottery;
	bool aging;
	char ignore_hosts[MAX_HOSTS][BUFFER_MAX];
	char get_nodes_strat[BUFFER_MAX];
	char dir[BUFFER_MAX];
	char data_dir[BUFFER_MAX];
	char log_dir[BUFFER_MAX];
} ConfigInfo;

typedef struct {
    double shares;
    char project[BUFFER_MAX];
} Shares;

#endif // types_h_INCLUDED
