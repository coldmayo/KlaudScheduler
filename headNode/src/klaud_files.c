#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <ctype.h>
#include "../includes/utils.h"
#include "../includes/types.h"
#include "../includes/klaud_files.h"

static char *trim_whitespace(char *str) {
    while (isspace((unsigned char)*str)) str++;
    if (*str == '\0') return str;

    char *end = str + strlen(str) - 1;
    while (end > str && isspace((unsigned char)*end)) end--;
    end[1] = '\0';
    return str;
}

// On failure (unreadable file, too many/long commands) returns a job with
// num_commands == 0 and command[0] == '\0'; callers should check that.
E_Job read_klaud_file(char *file_name) {
    E_Job job_info;
    memset(&job_info, 0, sizeof job_info);   // zero cores, num_commands, command, outfile
    job_info.cores = 1;                      // default if no --num_cores given

    char *file_conts = read_file(file_name);
    if (!file_conts) return job_info;

    char *running = file_conts;
    char *token;
    bool ok = true;

    while ((token = strsep(&running, "\n")) != NULL) {
        char *line = trim_whitespace(token);
        if (line[0] == '\0') continue;

        if (strncmp(line, "#KLAUD", 6) == 0) {
            if (strstr(line, "--outfile")) {
                sscanf(line, "#KLAUD --outfile=\"%255[^\"]\"", job_info.outfile);
            }
            if (strstr(line, "--num_cores")) {
                int n = 0;
                if (sscanf(line, "#KLAUD --num_cores=%d", &n) == 1 &&
                    n > 0 && n <= MAX_CPUS) {
                    job_info.cores = n;
                    }
            }
            continue;
        }

        if (line[0] == '#') continue;        // shebang and comments

        if (job_info.num_commands >= MAX_COMMS ||
            strlen(line) >= BUFFER_MAX) {
            ok = false;
        break;
            }
            snprintf(job_info.commands[job_info.num_commands], BUFFER_MAX, "%s", line);
            job_info.num_commands++;
    }
    free(file_conts);                        // safe: free the original pointer, not `running`

    if (!ok) {
        job_info.num_commands = 0;
        return job_info;
    }

    // Join all commands into one string: "cmd1 ; cmd2 ; ..."
    size_t len = 0;
    job_info.command[0] = '\0';
    for (int i = 0; i < job_info.num_commands; i++) {
        int n = snprintf(job_info.command + len, sizeof job_info.command - len,
                         "%s%s", i > 0 ? " ; " : "", job_info.commands[i]);
        if (n < 0 || (size_t)n >= sizeof job_info.command - len) {
            job_info.command[0] = '\0';      // would have truncated
            job_info.num_commands = 0;
            break;
        }
        len += (size_t)n;
    }

    return job_info;
}
