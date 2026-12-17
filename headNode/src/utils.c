#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <dirent.h>
#include <limits.h>
#include <pthread.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <limits.h>
#include <ctype.h>
#include "../includes/types.h"
#include "../includes/logger.h"

#define BUFFER_MAX 1024
#define MAX_IGNORE_HOSTS 100

// Literally a file of random smaller functions that I think can be helpful in multiple other files

pthread_mutex_t file_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_once_t config_once = PTHREAD_ONCE_INIT;
static ConfigInfo *config_cache = NULL;

int save_json(const char *path, cJSON *root) {
    if (!root) {
        log_message("save_json: No JSON found", WARN);
        return -1;
    }
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    char *text = cJSON_Print(root);
    if (!text) {
        log_message("save_json: unable to parse JSON", WARN);
        return -1;
    }
    FILE *f = fopen(tmp, "w");
    if (!f) {
        free(text);
        log_message("Unable to open JSON file", WARN);
        return -1;
    }
    fputs(text, f);
    fclose(f);
    free(text);
    return rename(tmp, path);
}

char * read_file(char * file_name) {
	FILE * f;
	f = fopen(file_name, "rb");
    if (!f) {
        log_message("read_file: Unable to open file", WARN);
        return NULL;
    }
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	rewind(f);
	char * str = malloc(size+1);
	fread(str, 1, size, f);
	str[size] = '\0';
	fclose(f);
	return str;
}

static void set_bool(bool *dst, const char *val) {
    if (strcmp(val, "true") == 0)       *dst = true;
    else if (strcmp(val, "false") == 0) *dst = false;
}

static void load_config(void) {
    ConfigInfo *info = calloc(1, sizeof *info);
    if (!info) {
        log_message("load_config: unable to calloc", WARN);
        return;
    }

    const char *home = getenv("HOME");
    if (!home) home = ".";

    char buf[PATH_MAX];

    sprintf(info->priority_type, "%s", "FIFO");
    sprintf(info->get_nodes_strat, "%s", "SSH");
    info->lottery = false;
    info->aging = true;

    sprintf(info->dir, "%s/KlaudScheduler/headNode", home);
    
    sprintf(info->data_dir,"%s", "/home/shared");
    sprintf(info->log_dir , "%s/KlaudScheduler/logs", home);

    int n_hosts = 0;
    sprintf(info->ignore_hosts[n_hosts++], "%s", "127.0.0.1");
    sprintf(info->ignore_hosts[n_hosts++], "%s", "::1");

    snprintf(buf, sizeof buf, "%s/.klaudrc", home);
    FILE *f = fopen(buf, "r");
    if (f) {
        char line[BUFFER_MAX];
        while (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\r\n")] = '\0';

            char *p = line;
            while (isspace((unsigned char)*p)) p++;
            if (*p == '#' || *p == '\0') continue;

            char *save = NULL;
            char *key = strtok_r(p, " \t", &save);
            char *val = strtok_r(NULL, " \t", &save);
            if (!key || !val) continue;

            if (strcmp(key, "set-priority-lottery") == 0) set_bool(&info->lottery, val);
            else if (strcmp(key, "set-priority-aging") == 0) set_bool(&info->aging, val);
            else if (strcmp(key, "set-priority") == 0) sprintf(info->priority_type, "%s", val);
            else if (strcmp(key, "set-nodes-strat") == 0) sprintf(info->get_nodes_strat, "%s", val);
            else if (strcmp(key, "set-dir") == 0) sprintf(info->dir, "%s", val);
            else if (strcmp(key, "policy-type") == 0) sprintf(info->policy_type, "%s", val);
            else if (strcmp(key, "ignore-host") == 0) {
                for (char *h = val; h && n_hosts < MAX_IGNORE_HOSTS;
                     h = strtok_r(NULL, " \t", &save)) {
                    char *copy = strdup(h);
                if (copy) sprintf(info->ignore_hosts[n_hosts++], "%s" , copy);
                     }
            }
        }
        fclose(f);
    }
    config_cache = info;
}

const ConfigInfo *get_config_info(void) {
    pthread_once(&config_once, load_config);
    return config_cache;
}

int lock_jobs(void) {
    const ConfigInfo * config = get_config_info();
    char path[BUFFER_MAX];
    sprintf(path, "%s/jobs.lock", config->data_dir);
    int fd = open(path, O_CREAT | O_RDWR, 0660);
    if (fd < 0) return -1;
    fchmod(fd, 0660);
    if (flock(fd, LOCK_EX) < 0) { close(fd); return -1; }
    return fd;
}

void unlock_jobs(int fd) {
    if (fd >= 0) {
        close(fd);
    }
}

bool allowed_ip(const char *ip) {
    const ConfigInfo * config = get_config_info();

    if (!config) {
        return false;
    }

    for (int i = 0; config->ignore_hosts[i] != "\0"; i++) {
        if (strcmp(ip, config->ignore_hosts[i]) == 0) {
            return false;
        }
    }

    return true;
}



char ** get_ip_hosts() {
    char ** nodes = calloc(101, sizeof(char *));
	FILE * hosts = fopen("/etc/hosts", "r");
    char mess[BUFFER_MAX];
	if (!hosts) {
	    log_message("Failed to open /etc/hosts", ERROR);
	    return NULL;
	}
	
	char line[BUFFER_MAX];

	int i = 0;
	while(fgets(line, sizeof(line), hosts)) {
		if (line[0] == '#' || line[0] == '\n') continue;

		char *line_cpy = strdup(line);
    if (!line_cpy) {
        log_message("strdup failed", WARN);
        continue;
    }

    char *line_ip = strtok(line_cpy, " \t\n");

    if (line_ip) {
        sprintf(mess, "Checking IP: %s\n", line_ip);
        log_message(mess, INFO);

    if (allowed_ip(line_ip)) {
        sprintf(mess, "allowed: %s, i=%d\n", line_ip, i);
        log_message(mess, INFO);
        nodes[i] = strdup(line_ip);

        sprintf(mess, "strdup done: %p\n", (void *)nodes[i]);
        log_message(mess, DEBUG);

        i++;
    }
}

        free(line_cpy);
		
	}

	fclose(hosts);
	nodes[i] = NULL;
	return nodes;
}

cJSON * read_json(char * filename) {
    FILE * fp = fopen(filename, "a+");
    char mess[BUFFER_MAX];
    if (!fp) {
        sprintf(mess, "Error opening file: %s\n", filename);
        log_message(mess, WARN);
        return cJSON_CreateArray();
    }
    cJSON * array = NULL;

    fseek(fp, 0, SEEK_END);
    long file_size = ftell(fp);
    rewind(fp);

    if (file_size > 0) {
        char *buffer = (char *)malloc(file_size + 1);
        fread(buffer, 1, file_size, fp);
        buffer[file_size] = '\0';

        array = cJSON_Parse(buffer);
        free(buffer);
    } else {
        array = cJSON_CreateArray();
    }
    fclose(fp);
    return array;
}

char * ip_alias(char * ip) {
    FILE * hosts = fopen("/etc/hosts", "r");
    if (!hosts) {
        log_message("Unable to read /etc/hosts", WARN);
        return NULL;
    }

    char line[200];
    char *result = NULL;

    while (fgets(line, sizeof(line), hosts)) {
        if (line[0] == '#' || line[0] == '\n') continue;

        char *line_cpy = strdup(line);
        char *line_ip = strtok(line_cpy, " \t\n");

        if (line_ip && strcmp(line_ip, ip) == 0) {
            char *alias = strtok(NULL, " \t\n");
            if (alias) {
                result = strdup(alias);
                free(line_cpy);
                break;
            }
        }
        free(line_cpy);
    }

    fclose(hosts);
    return result;
}

void gen_rankfile(int id, CPUout c) {

    const ConfigInfo * config = get_config_info();

    char file_name[BUFFER_MAX];
    sprintf(file_name, "%s/%d_rankfile.txt", config->dir, id);
    FILE *file = fopen(file_name, "w+");
        
    for (int i = 0; c.hosts[i] != "\0"; i++) {
	    fprintf(file, "rank %d=%s slot=%d\n", i, ip_alias(c.hosts[i]), c.cpu_cores[i]);
	}
	
	fclose(file);
}

int cpu_ranks(char * hostname, int id) {
    const ConfigInfo * config = get_config_info();

    char file_name[BUFFER_MAX];
    sprintf(file_name, "%s/%d_rankfile.txt", config->dir, id);
    FILE *file = fopen(file_name, "r");
    if (!file) return 0;

    char line[BUFFER_MAX];
    int count = 0;

    while (fgets(line, sizeof(line), file)) {
        char *rank_ptr = strstr(line, "rank ");
        if (!rank_ptr) continue;

        char *eq = strchr(rank_ptr, '=');
        if (!eq) continue;

        char *host = strtok(eq+1, " \t\n");
        if (host && strcmp(host, hostname) == 0) {
            count++;
        }
    }

    fclose(file);
    return count;
}

int get_dispatch_count(void) {
    DIR *proc = opendir("/proc");

    if (!proc) {
        log_message("Failed to open /proc", WARN);
        return 0;
    }

    struct dirent *entry;
    int count = 0;

    while ((entry = readdir(proc)) != NULL) {
        if (entry->d_type != DT_DIR)
            continue;

        char *end;
        strtol(entry->d_name, &end, 10);

        if (*end != '\0')
            continue;

        char comm_path[PATH_MAX];
        snprintf(comm_path, sizeof(comm_path), "/proc/%s/comm", entry->d_name);

        FILE *fp = fopen(comm_path, "r");

        if (!fp)
            continue;

        char process_name[256];

        if (fgets(process_name, sizeof(process_name), fp)) {
            process_name[strcspn(process_name, "\n")] = '\0';

            if (strcmp(process_name, "dispatch") == 0) {
                count++;
            }
        }

        fclose(fp);
    }

    closedir(proc);

    return count;
}

bool contains_str(char *arr[], int size, const char *target) {
    for (int i = 0; i < size; i++) {
        if (strcmp(arr[i], target) == 0) {
            return true;
        }
    }
    return false;
}
