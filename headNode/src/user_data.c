#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <limits.h>
#include <pwd.h>
#include <sys/types.h>
#include "cJSON.h"
#include "../includes/utils.h"
#include "../includes/logger.h"

#include "../includes/user_data.h"

#define PATH_MAX 4096

static int users_path(char *buf, size_t len) {
    const ConfigInfo *config = get_config_info();
    if (!config) {
        log_message("users_path: config unavailable", WARN);
        return -1;
    }
    snprintf(buf, len, "%s/users.json", config->data_dir);
    return 0;
}

// Write to temp file, flush to disk, then atomically replace
static int write_json_atomic(const char *path, const cJSON *root) {
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);

    char *s = cJSON_Print(root);
    if (!s) return -1;

    FILE *fp = fopen(tmp, "w");
    if (!fp) { free(s); return -1; }

    int ok = fputs(s, fp) >= 0;
    ok = (fflush(fp) == 0) && ok;
    ok = (fsync(fileno(fp)) == 0) && ok;
    ok = (fclose(fp) == 0) && ok;
    free(s);

    if (!ok || rename(tmp, path) != 0) {
        remove(tmp);
        return -1;
    }
    return 0;
}

static cJSON *find_user(cJSON *arr, const char *name) {
    cJSON *u;
    cJSON_ArrayForEach(u, arr) {
        cJSON *n = cJSON_GetObjectItemCaseSensitive(u, "user");
        if (cJSON_IsString(n) && strcmp(n->valuestring, name) == 0)
            return u;
    }
    return NULL;
}

int init_userData(void) {
    char path[PATH_MAX];
    if (users_path(path, sizeof(path)) != 0) return -1;

    if (access(path, F_OK) == 0) return 0;

    log_message("init_userData: users.json does not exist, creating", WARN);
    cJSON *arr = cJSON_CreateArray();
    int rc = write_json_atomic(path, arr);
    cJSON_Delete(arr);
    return rc;
}

int new_user(pid_t uid) {
    char path[PATH_MAX];
    if (users_path(path, sizeof(path)) != 0) return -1;

    struct passwd pwd, *pw = NULL;
    char buf[1024];
    if (getpwuid_r(uid, &pwd, buf, sizeof(buf), &pw) != 0 || !pw) {
        log_message("new_user: unknown uid", WARN);
        return -1;
    }

    int rc = -1;
    int lk = lock_jobs();

    cJSON *arr = read_json(path);
    if (!arr) arr = cJSON_CreateArray();
    else if (!cJSON_IsArray(arr)) {
        log_message("new_user: users.json malformed", ERROR);
        goto out;
    }

    if (find_user(arr, pw->pw_name)) {
        log_message("new_user: user already exists", WARN);
        rc = 0;
        goto out;
    }

    cJSON *user = cJSON_CreateObject();
    cJSON_AddStringToObject(user, "user", pw->pw_name);
    cJSON_AddNumberToObject(user, "storage_usage_bytes", 0);
    cJSON_AddNumberToObject(user, "cpu_seconds_used", 0);
    cJSON_AddNumberToObject(user, "tot_processors_used", 0);
    cJSON_AddNumberToObject(user, "jobs_submitted", 0);
    cJSON_AddNumberToObject(user, "jobs_completed", 0);
    cJSON_AddNumberToObject(user, "jobs_failed", 0);
    cJSON_AddNumberToObject(user, "storage_quota_bytes", 3.0 * 1024 * 1024 * 1024);
    cJSON_AddNumberToObject(user, "max_nodes", 4);
    cJSON_AddNumberToObject(user, "max_walltime_sec", 14400);
    cJSON_AddStringToObject(user, "project", "none");
    cJSON_AddStringToObject(user, "role", "user");
    cJSON_AddStringToObject(user, "enabled", "true");
    cJSON_AddStringToObject(user, "email", "none");
    cJSON_AddItemToArray(arr, user);

    rc = write_json_atomic(path, arr);

    out:
        cJSON_Delete(arr);
        unlock_jobs(lk);
        return rc;
}

int user_update(const char *name, UserField field, double value, int set) {
    if ((unsigned)field >= USER_FIELD_COUNT) return -1;

    char path[PATH_MAX];
    if (users_path(path, sizeof(path)) != 0) return -1;

    const char *key = user_field_keys[field];
    int rc = -1;
    int lk = lock_jobs();

    cJSON *users = read_json(path);
    if (!users) users = cJSON_CreateArray();
    else if (!cJSON_IsArray(users)) {
        log_message("user_update: users.json malformed", ERROR);
        goto out;
    }

    cJSON *user = find_user(users, name);
    if (!user) {
        log_message("user_update: user not found", WARN);
        goto out;
    }

    cJSON * item = cJSON_GetObjectItemCaseSensitive(user, key);
    if (!item) {
        item = cJSON_AddNumberToObject(user, key, 0);   // default old entries
        if (!item) goto out;
    } else if (!cJSON_IsNumber(item)) {
        log_message("user_update: field is not a number", ERROR);
        goto out;
    }

    double new_val = set ? value : item->valuedouble + value;
    if (new_val < 0) new_val = 0;
    cJSON_SetNumberValue(item, new_val);

    rc = write_json_atomic(path, users);

    out:
        if (users) cJSON_Delete(users);
        unlock_jobs(lk);
        return rc;
}

static int user_set_string(const char *name, UserStrField field, const char *value) {
    if (!name || !value || (unsigned)field >= 4) return -1;

    char path[PATH_MAX];
    if (users_path(path, sizeof(path)) != 0) return -1;

    const char *key = user_str_keys[field];
    int rc = -1;
    int lk = lock_jobs();

    cJSON *users = read_json(path);
    if (!users || !cJSON_IsArray(users)) {
        log_message("user_set_string: users.json missing or malformed", ERROR);
        goto out;
    }

    cJSON *user = find_user(users, name);
    if (!user) {
        log_message("user_set_string: user not found", WARN);
        goto out;
    }

    cJSON *item = cJSON_GetObjectItemCaseSensitive(user, key);
    if (item && !cJSON_IsString(item)) {
        log_message("user_set_string: field is not a string", ERROR);
        goto out;
    }

    cJSON *fresh = cJSON_CreateString(value);
    if (!fresh) goto out;

    if (item) {
        if (!cJSON_ReplaceItemInObjectCaseSensitive(user, key, fresh)) {
            cJSON_Delete(fresh);
            goto out;
        }
    } else {
        cJSON_AddItemToObject(user, key, fresh);
    }

    rc = write_json_atomic(path, users);

    out:
    if (users) cJSON_Delete(users);
    unlock_jobs(lk);
    return rc;
}

// Pass -1 for the unused field. Returns a copy (cJSON_Delete it), or NULL.
cJSON *user_return(const char *name, UserField int_f, UserStrField str_f) {
    if (!name) return NULL;

    const char *key = NULL;
    if ((int)int_f >= 0 && (int)int_f < USER_FIELD_COUNT) {
        key = user_field_keys[int_f];
    } else if ((int)str_f >= 0 && (int)str_f < 4) {
        key = user_str_keys[str_f];
    } else {
        log_message("user_return: no valid field requested", WARN);
        return NULL;
    }

    char path[PATH_MAX];
    if (users_path(path, sizeof(path)) != 0) return NULL;

    cJSON *users = read_json(path);
    cJSON *user = find_user(users, name);
    if (!user) {
        log_message("user_return: username not recognized", WARN);
        cJSON_Delete(users);
        return NULL;
    }

    cJSON *item = cJSON_Duplicate(cJSON_GetObjectItemCaseSensitive(user, key), 1);
    cJSON_Delete(users);
    return item;
}

int update_storageUse(const char *name, double add) {
    return user_update(name, USER_STORAGE_USE, add, 0);
}
int update_s_quota(const char *name, double bytes) {
    return user_update(name, USER_STORAGE_QUOTA, bytes, 1);
}
int record_job_submitted(const char *name) {
    return user_update(name, USER_JOBS_SUBMITTED, 1, 0);
}
int record_job_completed(const char *name) {
    return user_update(name, USER_JOBS_COMPLETED, 1, 0);
}
int record_job_failed(const char *name) {
    return user_update(name, USER_JOBS_FAILED, 1, 0);
}
int update_cpu_sec(const char * name, double seconds) {
    return user_update(name, USER_CPU_SECONDS, seconds, 0);
}

int update_proc_used(const char *name, int num) {
    return user_update(name, USER_PROCESSORS_USED, num, 0);
}

int chg_email(const char *name, const char *email) {
    return user_set_string(name, USER_STR_EMAIL, email);
}
int update_project(const char *name, const char *p) {
    return user_set_string(name, USER_STR_PROJECT, p);
}

char *project_return(const char *name) {
    cJSON *item = user_return(name, -1, USER_STR_PROJECT);
    char *s = cJSON_IsString(item) ? strdup(item->valuestring) : NULL;
    cJSON_Delete(item);
    return s;   // caller frees
}

double cpu_sec_return(const char *name) {
    cJSON *item = user_return(name, USER_CPU_SECONDS, -1);
    double v = cJSON_IsNumber(item) ? item->valuedouble : 0.0;
    cJSON_Delete(item);
    return v;
}

double proc_used_return(const char *name) {
    cJSON *item = user_return(name, USER_PROCESSORS_USED, -1);
    double v = cJSON_IsNumber(item) ? item->valuedouble : 0.0;
    cJSON_Delete(item);
    return v;
}
