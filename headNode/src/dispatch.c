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

#define BUFFER_MAX 1024

pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t cpu_available = PTHREAD_COND_INITIALIZER;
extern char **environ;

char * hostlist(CPUout * c, int id) {
    char * hosts = malloc(70 * sizeof(char));
    hosts[0] = '\0';
    for (int i = 0; c->hosts[i] != NULL; i++) {
        char num[4];
        if (i == 0) {
            strcat(hosts, ip_alias(c->hosts[i]));
            strcat(hosts, ":");
            sprintf(num, "%d", cpu_ranks(ip_alias(c->hosts[i]), id));
            strcat(hosts, num);
        } else if (strcmp(c->hosts[i], c->hosts[i-1]) != 0) {
            strcat(hosts, ",");
            strcat(hosts, ip_alias(c->hosts[i]));
            strcat(hosts, ":");
            sprintf(num, "%d", cpu_ranks(ip_alias(c->hosts[i]), id));
            strcat(hosts, num);
        }
    }
    return hosts;
}

// for now, just doing jobs in submission order (First Come first Serve)
cJSON * find_job() {
    char mess[BUFFER_MAX];
    const ConfigInfo * config = get_config_info();
    if (!config || !config->data_dir) {
        log_message("find_job: config unavailable", WARN);
        return NULL;
    }

    struct passwd pwd, *pw = NULL;
    char pwbuf[1024];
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
        
        uid_t uid = getuid();
        struct passwd *pw = getpwuid(uid);

        // Safe pointer checking
        if (!status || !priority || !max_time || !user) {
            log_message("Cancelling job: missing fields", INFO);
            cancel_job(id->valueint, true);
            continue;
        }

        if (strcmp(status->valuestring, "QUEUED") == 0 && strcmp(user->valuestring, pw->pw_name) == 0) {
            double prior = priority->valuedouble;
            sprintf(mess, "QUEUED job found with priority %f", prior);
            log_message(mess, INFO);
            if (prior > biggest) {
                sprintf(mess, "New highest priority: %f", prior);
                log_message(mess, DEBUG);
                biggest = prior;
                if (biggest_job) {
                    cJSON_Delete(biggest_job);
                }
                biggest_job = cJSON_Duplicate(job, 1);
                if (!biggest_job) {
                    log_message("Failed to duplicate job", WARN);
                }
            }
        }
    }

    //printf("Highest priority found: %d\n", biggest);
    cJSON_Delete(jobs_array);

    if (biggest == 0) {
        return NULL;
    }

    return biggest_job;
}

void clean_up(cJSON * job, CPUout * c, double time) {
    if (!job || !c) {
        log_message("NULL JOB or CPUout in cleanup()", WARN);
    }
    cJSON * id = cJSON_GetObjectItem(job, "job_id");
    char mess[BUFFER_MAX];
    sprintf(mess, "change job %s status to DONE", id->valuestring);
    log_message(mess, INFO);
    chg_status(atoi(id->valuestring));
    update_time(time);
    for (int i = 0; c->hosts[i] != NULL && i < 20; i++) {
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

    char cmd_copy[512];
    snprintf(cmd_copy, sizeof(cmd_copy), "%s", command);

    char *argv[64];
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
    CPUout * c = input->c;
    time_t start = input->start;
    time_t end;
    char * hosts;
    char mess[BUFFER_MAX];
    log_message("Starting Execution", INFO);
    //char cmd[700];
    char rankfile_name[BUFFER_MAX];
    
    const ConfigInfo * config = get_config_info();
    if (!config || !config->data_dir) {
        log_message("execute_job: config unavailable", WARN);
        return NULL;
    }

    cJSON * job_copy = cJSON_Duplicate(input->job, 1);
    free(input);

    if (!job_copy) {
        log_message("Failed to duplicate JSON info for job :(", INFO);
        goto clean_cpu;
    }
	cJSON * run = cJSON_GetObjectItem(job_copy, "command");
	cJSON * id = cJSON_GetObjectItem(job_copy, "job_id");
	cJSON * outf = cJSON_GetObjectItem(job_copy, "output");

    if (!config || !config->dir || !cJSON_IsString(run) || !cJSON_IsString(id)) {
        log_message("execute_job: bad job or config", ERROR);
        return NULL;
    }
	
	char outfile[255];
	if (strcmp("\0", outf->valuestring) == 0) {
	    sprintf(outfile, "%s_output.out", id->valuestring);
	} else {
	    sprintf(outfile, "%s", outf->valuestring);
	}
	
	gen_rankfile(atoi(id->valuestring), c);

	// rankfile format: rank <rank_id>=<hostname> slot=<core_binding>
	// make rankfile for every task it seems

    hosts = hostlist(c, atoi(id->valuestring));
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
        int status;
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
    time(&end);
    pthread_mutex_lock(&lock);
    clean_up(job_copy, c, difftime(end, start));
    pthread_mutex_unlock(&lock);
    
    // cleaning
    
    remove(rankfile_name);
    cJSON_Delete(job_copy);
clean_cpu:
    fflush(stdout);
    for (int i = 0; i < c->num_hosts; i++) {
        free(c->hosts[i]);
    }
    free(c->cpu_cores);
    free(c);
    
    pthread_cond_signal(&cpu_available);
    return NULL;
}

void cpu_avail(int cpu_num, CPUout * c) {
    memset(c, 0, sizeof(CPUout));
    int * cpus_needed = malloc(sizeof(int) * cpu_num);
    if (!cpus_needed) {
        c->free = false;
        return;
    }
    char file_path[BUFFER_MAX];
    char mess[BUFFER_MAX];
    
    const ConfigInfo * config = get_config_info();
    if (!config || !config->data_dir) {
        log_message("cpu_avail: config unavailable", WARN);
        return;
    }

    sprintf(file_path, "%s/nodes.json", config->data_dir);
    
    cJSON *root = read_json(file_path);

    if (!root || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        free(cpus_needed);
        c->free = false;
        return;
    }

    cJSON *node_array = cJSON_GetObjectItem(root, "nodes");

    if (!node_array || !cJSON_IsArray(node_array)) {
        cJSON_Delete(root);
        free(cpus_needed);
        c->free = false;
        return;
    }

    int cpu_av = 0;
    cJSON * node = NULL;
    cJSON_ArrayForEach(node, node_array) {
        cJSON * host = cJSON_GetObjectItem(node, "hostname");
        cJSON * cpus = cJSON_GetObjectItem(node, "cpus");

        if (!host || !cpus || !host->valuestring) continue;

        cJSON * cpu = NULL;
        cJSON * cpu_item = NULL;
        cJSON_ArrayForEach(cpu_item, cpus) {
            cpu = cpu_item;
            cJSON * core = cJSON_GetObjectItem(cpu, "core #");
            cJSON * status = cJSON_GetObjectItem(cpu, "avail");

            if (!core || !status || !core->valuestring || !status->valuestring) continue;

            if (strcmp(status->valuestring, "FREE") == 0) {
                cpus_needed[cpu_av] = atoi(core->valuestring);
                c->hosts[cpu_av] = strdup(host->valuestring);
                sprintf(mess, "%d %s", cpus_needed[cpu_av], c->hosts[cpu_av]);
                log_message(mess, INFO);
                if (!c->hosts[cpu_av]) {
                    for (int i = 0; i < cpu_av; i++) {
                        free(c->hosts[i]);
                    }
                    free(cpus_needed);
                    cJSON_Delete(root);
                    c->free = false;
                    return;
                }
                cpu_av++;
                if (cpu_av >= cpu_num) break;
            }
        }
        if (cpu_av >= cpu_num) break;
    }

    cJSON_Delete(root);
    c->num_hosts = cpu_av;
    if (cpu_av >= cpu_num) {
        c->cpu_cores = cpus_needed;
        c->free = true;
    } else {
        for (int i = 0; i < cpu_av; i++) {
            free(c->hosts[i]);
        }
        free(cpus_needed);
        c->free = false;
    }
}

void * check_time(void * args) {
    time_t start, check;
    time(&start);
	while (1) {
	    time(&check);
    	    double time_diff = difftime(check, start);
    	    if (time_diff >= 10.0) {
        		updateNodeHealth();
        		update_time(time_diff);
        		time(&start);
    		}
	}
}

// for now, only do CPU only jobs
int main() {
    int other_res;
    int i = 0;
    time_t start;
    char mess[BUFFER_MAX];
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
        cJSON * job = find_job();
        if (!job) {
            pthread_mutex_unlock(&lock);
            continue;
        }
        
        cJSON * job_id = cJSON_GetObjectItem(job, "job_id");
        sprintf(mess, "Found a job: %s\n", job_id->valuestring);
        log_message(mess, INFO);
        cJSON * resources = cJSON_GetObjectItem(job, "resources");
        if (!resources) {
            pthread_mutex_unlock(&lock);
            sprintf(mess, "Job %s missing resources field\n", job_id->valuestring);
            log_message(mess, ERROR);
            continue;
        }

        cJSON * cpu_num = cJSON_GetObjectItem(resources, "cpu");
        if (!cpu_num) {
            sprintf(mess, "Job %s missing cpu feild\n", job_id->valuestring);
            log_message(mess, ERROR);
            pthread_mutex_unlock(&lock);
            continue;
        }

        int cpuNum = cpu_num->valueint;
        sprintf(mess, "# CPUs required by job %s are %d\n", job_id->valuestring, cpuNum);
        log_message(mess, INFO);

        CPUout* c = malloc(sizeof(CPUout));
        cpu_avail(cpuNum, c);

        while (!c->free) {
            log_message("Not avail", INFO);
            free(c);
            pthread_cond_wait(&cpu_available, &lock);
            
            c=malloc(sizeof(CPUout));
            cpu_avail(cpuNum, c);
        }

	// Make a separate thread for executing the job
	
        sprintf(mess, "Found %d core(s) for job %s\n", cpuNum, job_id->valuestring);
        log_message(mess, INFO);

        // Make sure the job is set to running, we don't want the same job to happen multiple times
        cJSON * stat = cJSON_GetObjectItem(job, "status");
        sprintf(mess, "Changing status of job %d from %s to RUNNING\n", atoi(job_id->valuestring), stat->valuestring);
        log_message(mess, INFO);
        chg_status(atoi(job_id->valuestring));
        // Set the cores that will be used to Occupied so other jobs wont take them while this job is running
        int j = 0;
        for (j = 0; j < c->num_hosts; j++) {
            update_status(c->cpu_cores[j], c->hosts[j]);
        }

        pthread_t thread;
        EXECUTE* input = malloc(sizeof(EXECUTE));
        input->job = cJSON_Duplicate(job, 1);
        input->c = c;
        input->start = start;

        if (pthread_create(&thread, NULL, execute_job, input) != 0) {
            log_message("Failed to make pthread", ERROR);
            free(input->c);
            free(input);
            pthread_mutex_unlock(&lock);
            continue;
        }
        pthread_mutex_unlock(&lock);
        i++;
    }
    pthread_attr_destroy(&attr);
    return 0;
}
