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

#include "../includes/utils.h"
#include "../includes/current_jobs.h"
#include "../includes/types.h"
#include "../includes/nodes_list.h"
#include "../includes/node_status.h"
#include "../includes/logger.h"

pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t cpu_available = PTHREAD_COND_INITIALIZER;
extern char **environ;

char * hostlist(CPUout * c, int id, char * hosts) {
    hosts[0] = '\0';
    for (int i = 0; c->num_hosts>i; i++) {
        char num[5];
        char * hostname = ip_alias(c->hosts[i]);
        if (i == 0) {
            strcat(hosts, hostname);
            strcat(hosts, ":");
            sprintf(num, "%d", cpu_ranks(hostname, id));
            strcat(hosts, num);
        } else if (strcmp(c->hosts[i], c->hosts[i-1]) != 0) {
            strcat(hosts, ",");
            strcat(hosts, hostname);
            strcat(hosts, ":");
            sprintf(num, "%d", cpu_ranks(hostname, id));
            strcat(hosts, num);
        }
    }
    return hosts;
}

// for now, just doing jobs in submission order (First Come first Serve)
cJSON * find_job() {
	const ConfigInfo * config = get_config_info();
    if (!config) {
        log_message("find_job: config unavailable", WARN);
        return NULL;
    }

    struct passwd pwd, *pw = NULL;
    char pwbuf[BUFFER_MAX];
    if (getpwuid_r(getuid(), &pwd, pwbuf, sizeof pwbuf, &pw) != 0 || !pw) {
        log_message("find_job: could not look up current user", WARN);
        return NULL;
    }

    char file_path[PATH_MAX];
    sprintf(file_path, "%s/jobs.json", config->data_dir);

    cJSON * jobs_array = read_json(file_path);
    if (!jobs_array) {
        log_message("unable to read jobs.json", WARN);
        return NULL;
    }

    double biggest = -DBL_MAX;
    cJSON * biggest_job = NULL;
    cJSON * job = NULL;

    cJSON_ArrayForEach(job, jobs_array) {
        cJSON * status = cJSON_GetObjectItem(job, "status");
        cJSON * priority = cJSON_GetObjectItem(job, "priority");
        cJSON * user = cJSON_GetObjectItem(job, "user");
        cJSON * max_time = cJSON_GetObjectItem(job, "max_time");
        cJSON * id = cJSON_GetObjectItem(job, "id");


        // Safe pointer checking
        if (!cJSON_IsString(status) || !cJSON_IsNumber(priority) || !cJSON_IsString(user) || !max_time) {
            log_message("Cancelling job: missing fields", INFO);
            if (cJSON_IsString(id)) cancel_job(atoi(id->valuestring), true);
            continue;
        }


        if (priority->valuedouble > biggest && strcmp(status->valuestring, "QUEUED") == 0 && strcmp(user->valuestring, pw->pw_name) == 0) {
            cJSON *dup = cJSON_Duplicate(job, 1);
            if (!dup) { log_message("Failed to duplicate job", WARN); continue; }
            if (biggest_job) cJSON_Delete(biggest_job);
            biggest_job = dup;
            biggest = priority->valuedouble;
        }
    }

    //printf("Highest priority found: %d\n", biggest);
    cJSON_Delete(jobs_array);

    return biggest_job;
}

void clean_up(cJSON * job, CPUout * c, double time) {
    if (!job || !c) {
        log_message("NULL JOB or CPUout in cleanup()", WARN);
        return;
    }
    cJSON * id = cJSON_GetObjectItem(job, "job_id");
    char mess[BUFFER_MAX];
    sprintf(mess, "change job %s status to DONE", id->valuestring);
    log_message(mess, INFO);
    chg_status(atoi(id->valuestring));
    update_time(time);
    for (int i = 0; c->num_hosts>i && i < 20; i++) {
        //if (c->cpu_cores[i] == 0) continue;
        sprintf(mess, "Change core %d status from host %s\n", c->cpu_cores[i], c->hosts[i]);
        log_message(mess, INFO);
        update_status(c->cpu_cores[i], c->hosts[i]);
    }
    sprintf(mess, "Cleaned up job %s\n", id->valuestring);
    log_message(mess, INFO);
}

static pid_t spawn_job(const char *hosts, const char *rankfile, const char *command, const char *outfile) {
    char map[400];
    snprintf(map, sizeof(map), "rankfile:file=%s", rankfile);

    char cmd_copy[BUFFER_MAX];
    snprintf(cmd_copy, sizeof(cmd_copy), "%s", command);

    char *argv[BUFFER_MAX];
    int n = 0;
    argv[n++] = "mpirun";
    argv[n++] = "--host";
    argv[n++] = (char *)hosts;
    argv[n++] = "--map-by";
    argv[n++] = map;

    char *save = NULL;
    for (char *tok = strtok_r(cmd_copy, " \t", &save);
         tok && n < 63;
         tok = strtok_r(NULL, " \t", &save)) {
        argv[n++] = tok;
    }
    argv[n] = NULL;

    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, STDOUT_FILENO, outfile, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    posix_spawn_file_actions_adddup2(&fa, STDOUT_FILENO, STDERR_FILENO);

    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    posix_spawnattr_setpgroup(&attr, 0);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP);

    pid_t pid;
    int rc = posix_spawnp(&pid, "mpirun", &fa, &attr, argv, environ);

    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&attr);
    return rc == 0 ? pid : -1;
}

void * execute_job(void * args) {
    EXECUTE * input = (EXECUTE *) args;
    CPUout c = input->c;
    time_t start = input->start;
    time_t end;
    char hosts[BUFFER_MAX];
    char mess[BUFFER_MAX];
    char rankfile_name[BUFFER_MAX] = "";
    int status = 0;

    log_message("Starting Execution", INFO);
    //char cmd[700];
    
    const ConfigInfo * config = get_config_info();
    if (!config) {
        log_message("execute_job: config unavailable", WARN);
        goto release;
    }

    cJSON * job_copy = input->job;
    free(input);

    if (!job_copy) {
        log_message("Failed to duplicate JSON info for job :(", INFO);
        goto release;
    }
	cJSON * run = cJSON_GetObjectItem(job_copy, "command");
	cJSON * id = cJSON_GetObjectItem(job_copy, "job_id");
	cJSON * outf = cJSON_GetObjectItem(job_copy, "output");

    if (!config || !cJSON_IsString(run) || !cJSON_IsString(id)) {
        log_message("execute_job: bad job or config", ERROR);
        goto release;
    }
	
	char outfile[BUFFER_MAX];
	if (strcmp("\0", outf->valuestring) == 0) {
	    sprintf(outfile, "%s_output.out", id->valuestring);
	} else {
	    sprintf(outfile, "%s", outf->valuestring);
	}
	
	gen_rankfile(atoi(id->valuestring), &c);

	// rankfile format: rank <rank_id>=<hostname> slot=<core_binding>
	// make rankfile for every task it seems

    hostlist(&c, atoi(id->valuestring), hosts);
	sprintf(mess, "Hosts: %s\n", hosts);
    log_message(mess, INFO);
    sprintf(rankfile_name, "%s/%s_rankfile.txt", config->dir, id->valuestring);

	//snprintf(cmd, sizeof(cmd), "mpirun --host %s --map-by rankfile:file=%s ./%s > \"%s\" 2>&1", hosts, rankfile_name, run->valuestring, outfile);
    //printf("CMD: %s\n", cmd);
    pid_t pid = spawn_job(hosts, rankfile_name, run->valuestring, outfile);
    if (pid < 0) {
        log_message("Failed to spawn job", DEBUG);
    } else {
        set_job_pid(atoi(id->valuestring), pid);
        pid_t r;
        do { r = waitpid(pid, &status, 0); } while (r == -1 && errno == EINTR);

        set_job_pid(atoi(id->valuestring), 0);
        if (WIFSIGNALED(status)) {
            sprintf(mess, "Job killed by signal %d\n", WTERMSIG(status));
            log_message(mess, INFO);
        }
        else if (WIFEXITED(status) && WEXITSTATUS(status) != 0) {
            sprintf(mess, "Run failed, status=%d\n", WEXITSTATUS(status));
            log_message(mess, INFO);
        }
    }

    log_message("Finished!", INFO);
    
    // cleaning
    release:
        time(&end);
        pthread_mutex_lock(&lock);
        clean_up(job_copy, &c, difftime(end, start));
        pthread_cond_signal(&cpu_available);   // signal while holding the lock
        pthread_mutex_unlock(&lock);

        if (rankfile_name[0]) {
            remove(rankfile_name);
        }
        cJSON_Delete(job_copy);
        return NULL;
}

void cpu_avail(int cpu_num, CPUout * c) {

    memset(c, 0, sizeof *c);

    if (cpu_num <= 0 || cpu_num > MAX_CPUS) return;

    const ConfigInfo *config = get_config_info();
    if (!config) {
        log_message("cpu_avail: config unavailable", WARN);
        return;
    }

    char file_path[BUFFER_MAX];
    snprintf(file_path, sizeof(file_path), "%s/nodes.json", config->data_dir);
    
    cJSON *root = read_json(file_path);

    if (!root || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        c->free = false;
        return;
    }

    cJSON *node_array = cJSON_GetObjectItem(root, "nodes");

    if (!node_array || !cJSON_IsArray(node_array)) {
        cJSON_Delete(root);
        c->free = false;
        return;
    }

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
            if (++found >= cpu_num) goto scan_done;
        }
    }
    scan_done:
    cJSON_Delete(root);

    if (found < cpu_num) {
        //memset(c, 0, sizeof *c);
        return;
    }

    c->num_hosts = found;
    c->free = true;

    char mess[BUFFER_MAX];
    snprintf(mess, sizeof mess, "cpu_avail: reserved %d core(s), first is %d on %s", found, c->cpu_cores[0], c->hosts[0]);
    log_message(mess, INFO);
}

void * check_time(void * args) {
    (void)args;
    while (1) {
        sleep(10);
        updateNodeHealth();
        update_time(10.0);
    }
    return NULL;
}

// for now, only do CPU only jobs
int main() {
    int other_res;
    time_t start;
	if (get_dispatch_count() == 0) {
        set_all_Free();
    }
    pthread_t stat_thread;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);

    // Every 10 seconds track cpu health and update job uptime
    other_res = pthread_create(&stat_thread, NULL, check_time, NULL);
    if (other_res != 0) {
        log_message("Could not create thread :(", DEBUG);
    }
    while (1) {
        time(&start);
        pthread_mutex_lock(&lock);
        cJSON *job = find_job();
        if (!job) {
            pthread_mutex_unlock(&lock);
            sleep(1);                          // don't spin
            continue;
        }

        cJSON *job_id    = cJSON_GetObjectItem(job, "job_id");
        cJSON *resources = cJSON_GetObjectItem(job, "resources");
        cJSON *cpu_num   = resources ? cJSON_GetObjectItem(resources, "cpu") : NULL;

        if (!cJSON_IsString(job_id) || !cJSON_IsNumber(cpu_num) ||
            cpu_num->valueint <= 0 || cpu_num->valueint > MAX_CPUS) {
            log_message("Rejecting job: bad id/resources/cpu count", ERROR);
        if (cJSON_IsString(job_id)) cancel_job(atoi(job_id->valuestring), true);
        cJSON_Delete(job);
            pthread_mutex_unlock(&lock);
            continue;                          // otherwise it stays QUEUED and loops forever
            }

            int cpuNum = cpu_num->valueint;
            CPUout c;
            cpu_avail(cpuNum, &c);
            while (!c.free) {
                log_message("Not avail", INFO);
                pthread_cond_wait(&cpu_available, &lock);
                cpu_avail(cpuNum, &c);
            }

            chg_status(atoi(job_id->valuestring));
            for (int j = 0; j < c.num_hosts; j++)
                update_status(c.cpu_cores[j], c.hosts[j]);

        EXECUTE *input = malloc(sizeof *input);
        pthread_t thread;
        if (!input) {
            log_message("malloc failed", ERROR);
            clean_up(job, &c, 0);              // release cores
            cJSON_Delete(job);
        } else {
            input->job = job;                  // thread now owns it
            input->c = c;
            input->start = start;
            if (pthread_create(&thread, &attr, execute_job, input) != 0) {
                log_message("Failed to make pthread", ERROR);
                clean_up(job, &c, 0);
                cJSON_Delete(job);
                free(input);
            }
        }
        pthread_mutex_unlock(&lock);
    }
    pthread_attr_destroy(&attr);
    return 0;
}
