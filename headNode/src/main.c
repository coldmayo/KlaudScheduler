#include <stdio.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>
#include <pwd.h>

#include "../includes/current_jobs.h"
#include "../includes/types.h"
#include "../includes/klaud_files.h"
#include "../includes/user_data.h"

const char *list[7] = {"--num_cores", "--command", "--outfile", "--file", "--help", "--max_time"};

int check_args(const char *arg) {
    char temp[100];
    strncpy(temp, arg, sizeof(temp) - 1);
    temp[sizeof(temp) - 1] = '\0';

    char *token = strtok(temp, "=");
    if (!token) {
        return -1;
    }

    for (int i = 0; i < 6; i++) {
        if (strcmp(token, list[i]) == 0) {
            return i;
        }
    }
    return -1;
}

int get_info(int argc, char *argv[], E_Job *job) {
    char klaud_file[BUFFER_MAX];

    for (int i = 1; i < argc; i++) {
        int index = check_args(argv[i]);
		char * value;
        if (index == 0) {
            value = strchr(argv[i], '=');
            if (value) {
                job->cores = atoi(value + 1);
            } else {
				return -1;
            }
        } else if (index == 1) {
            value = strchr(argv[i], '=');
            if (value) {
                strncpy(job->command, value + 1, 255);
                job->command[255] = '\0';
                // Remove surrounding quotes if present
                int len = strlen(job->command);
                if (len >= 2 && job->command[0] == '"' && job->command[len-1] == '"') {
                  memmove(job->command, job->command + 1, len - 2);
                  job->command[len - 2] = '\0';
                }
            } else {
				return -1;
            }
        } else if (index == 2) {
            value = strchr(argv[i], '=');
            if (value) {
                strncpy(job->outfile, value+1, 255);
                job->outfile[255] = '\0';
                // Remove surrounding quotes if present
                int len = strlen(job->outfile);
                if (len >= 2 && job->outfile[0] == '"' && job->outfile[len-1] == '"') {
                  memmove(job->outfile, job->outfile + 1, len - 2);
                  job->outfile[len - 2] = '\0';
                }
            } else {
				return -1;
            }
            
        } else if (index == 3) {
			value = strchr(argv[i], '=');
			if (value) {
				strncpy(klaud_file, value+1, 255);
				klaud_file[255] = '\0';
				E_Job file_job = read_klaud_file(klaud_file);
				
					job->cores = file_job.cores;
					if (file_job.command) {
						strncpy(job->command, file_job.command, 255);
						job->command[255] = '\0';
					}
					if (file_job.outfile) {
						strncpy(job->outfile, file_job.outfile, 255);
						job->outfile[255] = '\0';
					}
				return 0;
			}
        } else if (index == 4) {
			return 1;
        } else if (index == 5) {
            value = strchr(argv[i], '=');
            if (!value) return -1;
    		char *s = value + 1;
            size_t slen = strlen(s);
    		if (slen >= 2 && s[0] == '"' && s[slen-1] == '"') {
        		s[slen-1] = '\0';
        		s++;
    		}
    		int hh = 0, mm = 0, ss = 0;
    		if (sscanf(s, "%d:%d:%d", &hh, &mm, &ss) != 3) {
        		return -1;
    		}
    		if (hh < 0 || mm < 0 || mm >= 60 || ss < 0 || ss >= 60) {
        		return -1;
    		}

    		job->max_time = (time_t)hh*3600 + (time_t)mm*60 + (time_t)ss;
    		return 0;
        } else {
            printf("Unknown argument: %s\n", argv[i]);
            return -1;
        }
    }
    return 0;
}

int main(int argc, char *argv[]) {
    if (argc == 1) {
wrong:
    	printf("Example Usage:\n");
        printf("1. klaudrun --num_cores=<num> --command=\"<command>\" --outfile=\"<output file>\"\n");
        printf("2. klaudrun --file=\"<batch file>\"\n");
        return EXIT_FAILURE;
    }
    
    E_Job job;
    int ret = get_info(argc, argv, &job);
	if (ret == -1) {
		goto wrong;
    } else if (ret == -2) {
		return EXIT_FAILURE;
    } else if (ret == 1) {
		printf("The klaudrun command is used for submitting jobs to the queue\n"
		"Synopsis\n"
		"\tklaudrun [--num_cores] [--command] [--outfile] [--help] [--file]\n"
		"Description\n"
		"\t--num_cores=cores\n\t\tSet the amount of cores to run the program on\n"
		"\t\tExample: --num_cores=4\n"
		"\t--command=command\n\t\tSpecifiy the program to be run\n"
		"\t\tExample: --command=\"./blingus\"\n"
		"\t--outfile=file\n\t\tSet the name of the file that records job output\n"
		"\t\tExample: --outfile=\"pingus.out\"\n"
		"\t--max_time=H:M:S time format\n\t\tSet the max amount time a job runs\n"
		"\t\tExample: --max_time=\"0:30:0\"\n"
		"\t--file=file\n\t\tProvide a klaud batch file with all job info\n"
		"\t\tExample: --file=\"pingus.klaud\"\n");
		return 0;
    }

    // Some error handling
    if (job.cores == 0) {
        goto wrong;
    } else if (strcmp(job.command, "\0") == 0) {
        goto wrong;
    }
    
    printf("Cores: %d\n", job.cores);
    printf("Command: %s\n", job.command);
    int id = gen_id();
    printf("Job ID: %d\n", id);

    uid_t uid = getuid();
    struct passwd *pw = getpwuid(uid);

	if (init_userData() != 0 || new_user(uid) != 0) {
    	printf("Failed to initialize user account\n");
	}

    save_job(id, job.command, job.cores, "idk", 0, get_priority(0, job.cores, id, pw->pw_name), job.outfile, "QUEUED", job.max_time);
	
    free(job.command);
    return 0;
}
