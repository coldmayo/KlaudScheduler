#ifndef user_data_h_INCLUDED
#define user_data_h_INCLUDED

int init_userData(void);
int update_storageUse(const char *name, double add);

typedef enum {
    USER_STORAGE_USE,
    USER_CPU_SECONDS,
    USER_PROCESSORS_USED,
    USER_JOBS_SUBMITTED,
    USER_JOBS_COMPLETED,
    USER_JOBS_FAILED,
    USER_STORAGE_QUOTA,
    USER_MAX_NODES,
    USER_MAX_WALLTIME,
    USER_FIELD_COUNT
} UserField;

typedef enum {
    USER_STR_PROJECT,
    USER_STR_EMAIL,
    USER_ROLE,
    USER_ENABLED
} UserStrField;

static const char *user_field_keys[9] = {
    "storage_usage_bytes",
    "cpu_seconds_used",
    "tot_processors_used",
    "jobs_submitted",
    "jobs_completed",
    "jobs_failed",
    "storage_quota_bytes",
    "max_nodes",
    "max_walltime_sec",
};

static const char *user_str_keys[4] = {
    "project",
    "email",
    "role",
    "enabled"
};

int init_userData(void);
int new_user(pid_t uid);

int update_storageUse(const char *name, double add);
int update_cpu_sec(const char *name, double seconds);
int update_proc_used(const char *name, int num);

int record_job_submitted(const char *name);
int record_job_completed(const char *name);
int record_job_failed(const char *name);

char * project_return(const char *name);
double cpu_sec_return(const char * name);
double proc_used_return(const char * name);

#endif // user_data_h_INCLUDED
