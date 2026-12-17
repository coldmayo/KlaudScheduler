// save all queued and running jobs to a JSON file

#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <unistd.h>
#include <pwd.h>
#include <sys/file.h>
#include "cJSON.h"

#include "../includes/utils.h"
#include "../includes/types.h"
#include "../includes/current_jobs.h"
#include "../includes/logger.h"
#include "../includes/share.h"
#include "../includes/user_data.h"

// Possible job status: RUNNING, QUEUED, DONE, CANCELLED

#include <signal.h>
#include <limits.h>

int set_job_pid(int id_, int pid_) {
    const ConfigInfo *config = get_config_info();
    if (!config) {
        log_message("set_job_pid: config unavailable", WARN);
        return 1;
    }
    
    char file_path[PATH_MAX], job_id[16];
    snprintf(file_path, sizeof(file_path), "%s/jobs.json", config->data_dir);
    snprintf(job_id, sizeof(job_id), "%d", id_);

    int lk = lock_jobs();
    if (lk < 0) return -1;

    int rc = -1;
    cJSON *jobs = read_json(file_path);
    cJSON *job = NULL;

    cJSON_ArrayForEach(job, jobs) {
        cJSON *id = cJSON_GetObjectItem(job, "job_id");
        if (!cJSON_IsString(id) || strcmp(id->valuestring, job_id) != 0) continue;

        cJSON *pid = cJSON_GetObjectItem(job, "PID");
        if (pid) cJSON_SetNumberValue(pid, pid_);
        else     cJSON_AddNumberToObject(job, "PID", pid_);

        rc = save_json(file_path, jobs);
        break;
    }

    cJSON_Delete(jobs);
    unlock_jobs(lk);
    return rc;
}


int kill_job(int pid, bool force) {
    if (pid <= 0) return -1;
    return kill(-pid, force ? SIGKILL : SIGTERM);
}

int cancel_job(int id_, bool force) {
    const ConfigInfo *config = get_config_info();
    if (!config) {
        log_message("cancel_job: config unavailable", WARN);
        return 1;
    }
    char file_path[PATH_MAX], job_id[16];
    char mess[BUFFER_MAX];
    snprintf(file_path, sizeof(file_path), "%s/jobs.json", config->data_dir);
    snprintf(job_id, sizeof(job_id), "%d", id_);

    int lk = lock_jobs();
    if (lk < 0) return -1;

    int rc = -1;
    cJSON *jobs = read_json(file_path);

    cJSON *target = NULL, *job = NULL;
    cJSON_ArrayForEach(job, jobs) {
        cJSON *id = cJSON_GetObjectItem(job, "job_id");
        if (cJSON_IsString(id) && strcmp(id->valuestring, job_id) == 0) {
            target = job;
            break;
        }
    }

    if (!target) {
        sprintf(mess, "Job %d not found\n", id_);
        log_message(mess, ERROR);
        goto out;
    }

    cJSON *status = cJSON_GetObjectItem(target, "status");
    cJSON *owner = cJSON_GetObjectItem(target, "user");
    struct passwd *pw = getpwuid(getuid());
  	if (!cJSON_IsString(owner) || !pw || strcmp(owner->valuestring, pw->pw_name) != 0) {
      	sprintf(mess, "Job %d belongs to another user", id_);
      	log_message(mess, ERROR);
      	goto out;
  	}
    const char *st = cJSON_IsString(status) ? status->valuestring : "";

    if (strcmp(st, "QUEUED") == 0) {
        cJSON_ReplaceItemInObject(target, "status", cJSON_CreateString("CANCELLED"));
        rc = save_json(file_path, jobs);

    } else if (strcmp(st, "RUNNING") == 0) {
        cJSON *pid = cJSON_GetObjectItem(target, "PID");
        int p = cJSON_IsNumber(pid) ? pid->valueint : 0;
        if (p <= 0) {
            sprintf(mess, "Job %d has no PID yet, try again in a moment", id_);
            log_message(mess, ERROR);
            goto out;
        }
        // Mark CANCELLED before signalling so the cleanup path doesn't record DONE
        cJSON_ReplaceItemInObject(target, "status", cJSON_CreateString("CANCELLED"));
        if (save_json(file_path, jobs) == 0) {
            if (kill_job(p, force) == 0) rc = 0;
            else perror("kill");
        }

    } else if (strcmp(st, "CANCELLED") == 0) {
        sprintf(mess, "Job %d already cancelled", id_);
        log_message(mess, DEBUG);
    } else if (strcmp(st, "DONE") == 0 || strcmp(st, "FAILED") == 0   || strcmp(st, "KILLED") == 0 || strcmp(st, "SPAWN_FAILED") == 0) {
        sprintf(mess, "Job %d already finished", id_);
        log_message(mess, DEBUG);
    } else {
        sprintf(mess, "Job %d has unexpected status '%s'", id_, st);
        log_message(mess, ERROR);
    }

    out:
    cJSON_Delete(jobs);
    unlock_jobs(lk);
    return rc;
}

// Higher the priority # the quicker it gets run
double get_priority(int time, int cpus, int id, const char * name) {
    const ConfigInfo * config = get_config_info();
    if (!config) {
        log_message("get_priority: config unavailable", WARN);
        return -1.0;
    }
    int pos = id - 1000;
    char mess[BUFFER_MAX];
    int ticket = rand() % 20;
	double weights[4] = {0.1, -1.0, -1.0, 1.0};

    if (!config->lottery) weights[3] = 0.0;
    if (!config->aging) weights[0] = 0.0;

	// priority functions
	double prior = 0;
	sprintf(mess, "Priority system: %s\n", config->priority_type);
	log_message(mess, DEBUG);
	if (strcmp(config->priority_type, "SJR") == 0) {
		prior = (time*weights[0]) + (cpus*weights[1]) + (ticket*weights[3]);
	} else if (strcmp(config->priority_type, "FIFO") == 0) {
    	prior = (time*weights[0]) + (pos*weights[2]) + (ticket*weights[3]);
	} else if (strcmp(config->priority_type, "FAIR_SHARE") == 0) {
        double S = share_norm(name);
        prior = S > 0.0 ? pow(2.0, -U_norm(name) / S) : 0.0;
	} else {
    	sprintf(mess, "Does not understand selected proirity system, assuming FIFO\n");
    	log_message(mess, WARN);
        prior = (time*weights[0]) + (pos*weights[2]) + (ticket*weights[3]);
	}

	return prior;
}

int gen_id(void) {

    const ConfigInfo * config = get_config_info();
    if (!config) {
        log_message("gen_id: config unavailable", WARN);
        return -1;
    }

    char file_path[BUFFER_MAX];
    sprintf(file_path, "%s/jobs.json", config->data_dir);
    cJSON * jobs_array = read_json(file_path);
    if (cJSON_GetArraySize(jobs_array) == 0) {
        return 1000;
    }
    int ind;
    cJSON * job = NULL;
    cJSON * id;
    cJSON_ArrayForEach(job, jobs_array) {
		id = cJSON_GetObjectItem(job, "job_id");
    }

    ind = atoi(id->valuestring);
    return ind+1;
}

int chg_status(int id_, JOB_RESULT res) {

    const ConfigInfo * config = get_config_info();
    if (!config) {
        log_message("chg_status: config unavailable", WARN);
        return -1;
    }

    char file_path[PATH_MAX], job_id[5];
    sprintf(file_path, "%s/jobs.json", config->data_dir);
	sprintf(job_id, "%d", id_);

    int lk = lock_jobs();
    if (lk < 0) return -1;

    int rc = -1;
    cJSON * jobs_array = read_json(file_path);
	cJSON * job = NULL;
    cJSON_ArrayForEach(job, jobs_array) {
        cJSON * id = cJSON_GetObjectItem(job, "job_id");
        cJSON * status = cJSON_GetObjectItem(job, "status");
        if (strcmp(id->valuestring, job_id) == 0 && strcmp(status->valuestring, "QUEUED") == 0) {
            cJSON_ReplaceItemInObject(job, "status", cJSON_CreateString("RUNNING"));
            cJSON_AddNumberToObject(job, "start_time", (double)time(NULL));
            break;
        } else if (strcmp(id->valuestring, job_id) == 0 && strcmp(status->valuestring, "RUNNING") == 0) {
            switch (res) {
                case JOB_FAILED:
                    cJSON_ReplaceItemInObject(job, "status", cJSON_CreateString("FAILED"));
                    break;
                case JOB_KILLED:
                    cJSON_ReplaceItemInObject(job, "status", cJSON_CreateString("KILLED"));
                    break;
                case JOB_OK:
                    cJSON_ReplaceItemInObject(job, "status", cJSON_CreateString("OK"));
                    break;
                default:
                    cJSON_ReplaceItemInObject(job, "status", cJSON_CreateString("SPAWN FAILED"));
                    break;
			}
            break;
        }
    }
    rc = save_json(file_path, jobs_array);
	cJSON_Delete(jobs_array);
    unlock_jobs(lk);
    return rc;
}

void update_time(double elapsed) {
    const ConfigInfo *config = get_config_info();
    if (!config) {
        log_message("update_time: config unavailable", WARN);
        return;
    }

    char file_path[PATH_MAX];
    snprintf(file_path, sizeof file_path, "%s/jobs.json", config->data_dir);

    int to_cancel[64], n = 0;
    time_t now = time(NULL);

    int lk = lock_jobs();
    if (lk < 0) {
        log_message("update_time: failed to acquire job lock", ERROR);
        return;
    }

    cJSON *jobs = read_json(file_path);
    if (!jobs || !cJSON_IsArray(jobs)) {
        log_message("update_time: could not read jobs.json, skipping", WARN);
        cJSON_Delete(jobs);          // safe on NULL
        unlock_jobs(lk);
        return;
    }

    bool dirty = false;
    cJSON *job = NULL;
    cJSON_ArrayForEach(job, jobs) {
        cJSON *status = cJSON_GetObjectItem(job, "status");
        cJSON *id = cJSON_GetObjectItem(job, "job_id");
        cJSON * user = cJSON_GetObjectItemCaseSensitive(job, "user");
        if (!cJSON_IsString(status) || !cJSON_IsString(id)) continue;

        if (strcmp(status->valuestring, "QUEUED") == 0) {
            cJSON *t = cJSON_GetObjectItem(job, "time");
            cJSON *prio = cJSON_GetObjectItem(job, "priority");
            cJSON *cpu = cJSON_GetObjectItem(cJSON_GetObjectItem(job, "resources"), "cpu");
            if (!cJSON_IsNumber(t) || !cJSON_IsNumber(prio) || !cJSON_IsNumber(cpu)) continue;

            cJSON_SetNumberValue(t, t->valuedouble + elapsed);
            cJSON_SetNumberValue(prio, get_priority(t->valuedouble, cpu->valueint, atoi(id->valuestring), user->valuestring));
            dirty = true;

        } else if (strcmp(status->valuestring, "RUNNING") == 0) {
            cJSON *start = cJSON_GetObjectItem(job, "start_time");
            cJSON *maxt = cJSON_GetObjectItem(job, "max_time");
            if (!cJSON_IsNumber(start) || !cJSON_IsNumber(maxt)) continue;

            if (maxt->valuedouble > 0 && start->valuedouble > 0 &&
                difftime(now, (time_t)start->valuedouble) >= maxt->valuedouble &&
                n < 64) {
                to_cancel[n++] = atoi(id->valuestring);
                }
        }
    }

    if (dirty && save_json(file_path, jobs) != 0) {
        log_message("update_time: failed to save jobs.json", ERROR);
    }
    cJSON_Delete(jobs);
    unlock_jobs(lk);

    // after unlocking: cancel_job takes the same lock
    for (int k = 0; k < n; k++) {
        if (cancel_job(to_cancel[k], true) < 0) {
            log_message("update_time: failed to cancel expired job", WARN);
        }
    }
}
int clear_queue () {

    const ConfigInfo * config = get_config_info();
    if (!config) {
        log_message("clear_queue: config unavailable", WARN);
        return -1;
    }

    char file_path[BUFFER_MAX];
    sprintf(file_path, "%s/jobs.json", config->data_dir);

    int lk = lock_jobs();
    if (lk < 0) {
        return -1;
    }

    FILE *fp = fopen(file_path, "w");
    if (fp == NULL) {
        log_message("clear_queue: failed to open jobs.json", ERROR);
        unlock_jobs(lk);
        return -1;
    }

	fclose(fp);
    unlock_jobs(lk);
	return 0;
}

void save_job(int id, const char *comm, int cpu, const char *mem, int gpu, double priority, const char *out, const char *stat, time_t max_time) {
    
    const ConfigInfo * config = get_config_info();
    if (!config) {
        log_message("save_job: config unavailable", WARN);
        return;
    }

    char file_path[PATH_MAX];
    sprintf(file_path, "%s/jobs.json", config->data_dir);

    int lk = lock_jobs();
    if (lk < 0) {
        log_message("save_job: failed to acquire job lock", ERROR);
        return;
    }
    
    cJSON *jobs_array = read_json(file_path);
    if (!jobs_array || !cJSON_IsArray(jobs_array)) {
        if (jobs_array) cJSON_Delete(jobs_array);
        jobs_array = cJSON_CreateArray();
    }
    uid_t uid = getuid();
    struct passwd *pw = getpwuid(uid);

    cJSON *job = cJSON_CreateObject();
    cJSON_AddStringToObject(job, "job_id", cJSON_Print(cJSON_CreateNumber(id)));
    cJSON_AddStringToObject(job, "user", pw->pw_name);
    cJSON_AddStringToObject(job, "project", project_return(pw->pw_name));
    cJSON_AddStringToObject(job, "command", comm);
    cJSON_AddNumberToObject(job, "PID", -1);
    cJSON *resources = cJSON_CreateObject();
    cJSON_AddNumberToObject(resources, "cpu", cpu);
    cJSON_AddStringToObject(resources, "memory", mem);
    cJSON_AddNumberToObject(resources, "gpu", gpu);
    cJSON_AddItemToObject(job, "resources", resources);

    cJSON_AddNumberToObject(job, "priority", priority);
    cJSON_AddNumberToObject(job, "time", 0);
    cJSON_AddNumberToObject(job, "start_time", 0);
    cJSON_AddNumberToObject(job, "max_time", (double)max_time);   // convert max_time to seconds
    cJSON_AddStringToObject(job, "output", out);
    cJSON_AddStringToObject(job, "status", stat);

    cJSON_AddItemToArray(jobs_array, job);

    FILE * fp = fopen(file_path, "w");
    if (fp) {
        char *json_string = cJSON_Print(jobs_array);
        fprintf(fp, "%s", json_string);
        free(json_string);
        fclose(fp);
    }

    cJSON_Delete(jobs_array);
    unlock_jobs(lk);
}
