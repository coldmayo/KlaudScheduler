#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "../includes/types.h"
#include "../includes/utils.h"
#include "../includes/user_data.h"

int unique_projs(char * projs[], int size) {
    ConfigInfo * config;
    config = get_config_info();

    char file_name[BUFFER_MAX];
    sprintf(file_name, "%s/users.json", config->data_dir);
    cJSON * user_array = read_json(file_name);

    cJSON *u;
    int ind = 0;
    cJSON_ArrayForEach(u, user_array) {
        cJSON *p = cJSON_GetObjectItemCaseSensitive(u, "project");
        if (cJSON_IsString(p) && ind < size && !contains_str(projs, ind, p->valuestring)) {
            projs[ind++] = strdup(p->valuestring);  // free these later
        }
    }
    cJSON_Delete(user_array);
    return ind;
}

double user_share(const char * project) {
    ConfigInfo * config;
    config = get_config_info();

    char file_name[BUFFER_MAX];
    sprintf(file_name, "%s/users.json", config->data_dir);
    cJSON * user_array = read_json(file_name);

    cJSON * proj;
    cJSON * u;
    double user_count = 0.0;
    
    cJSON_ArrayForEach(u, user_array) {
        proj = cJSON_GetObjectItem(u, "project");
        if (strcmp(proj->valuestring, project) == 0) {
            user_count++;
        }
	}
	cJSON_Delete(user_array);
    return 1.0/user_count;
}

double share_norm(const char * name) {
    ConfigInfo * config;
    config = get_config_info();

    char file_name[BUFFER_MAX];
    sprintf(file_name, "%s/alloc.json", config->data_dir);
    cJSON * alloc = read_json(file_name);
    
    char * projs[BUFFER_MAX];
    int projects_nums = unique_projs(projs, BUFFER_MAX);
    Shares proj_shares[projects_nums];
    char * project = project_return(name);
    if (alloc == NULL) {
        // every project has equal allocation
        double perc = 1/projects_nums;
        for (int i = 0; i < projects_nums; i++) {
            sprintf(proj_shares[i].project, "%s" , projs[i]);
            proj_shares[i].shares = perc;
        }
        cJSON_Delete(alloc);
    } else {
        // users can set allocation percentages for different projects via alloc.json
        double total = 0.0, mine = 0.0;
        for (int i = 0; i < projects_nums; i++) {
            double share = 1.0 / projects_nums;            // default: equal share
            cJSON *a = NULL;
            cJSON_ArrayForEach(a, alloc) {     // does nothing if alloc is NULL
                cJSON *perc = cJSON_GetObjectItemCaseSensitive(a, "percent");
                cJSON *proj = cJSON_GetObjectItemCaseSensitive(a, "project");
                if (cJSON_IsNumber(perc) && cJSON_IsString(proj) && perc->valuedouble >= 0
                    && strcmp(proj->valuestring, projs[i]) == 0) {
                    share = perc->valuedouble;
                    }
            }
            total += share;
            if (strcmp(projs[i], project) == 0) mine = share;
            free(projs[i]);
        }
        cJSON_Delete(alloc);
        if (mine <= 0.0 || total <= 0.0) {
            return (mine / total) * user_share(project);
        }
    }
    
    double S = 0.0;
    for (int i = 0; i < projects_nums; i++) {
        if (strcmp(proj_shares[i].project, project) == 0) {
            S = (user_share(project) * proj_shares[i].shares);
        }
    }
    return S;
}

double U_user(const char * name) {
    ConfigInfo * config;
    config = get_config_info();

    char file_name[BUFFER_MAX];
    sprintf(file_name, "%s/users.json", config->data_dir);
    cJSON * user_array = read_json(file_name);

	double ret = 0.0;
	cJSON * user;
	cJSON * proc;
	cJSON * cpu_sex;
	cJSON * u;

    cJSON_ArrayForEach(u, user_array) {
        user = cJSON_GetObjectItemCaseSensitive(u, "user");
        if (strcmp(name, user->valuestring) == 0) {
            proc = cJSON_GetObjectItem(u, "tot_processors_used");
            cpu_sex = cJSON_GetObjectItem(u, "cpu_seconds_used");
            ret += proc->valuedouble * cpu_sex->valuedouble;
            break;
        }
    }
    cJSON_Delete(user_array);
    return ret;
}

double U_tot() {
    ConfigInfo * config;
    config = get_config_info();

    char file_name[BUFFER_MAX];
    sprintf(file_name, "%s/users.json", config->data_dir);
    cJSON * user_array = read_json(file_name);

	double ret = 0.0;
	cJSON * proc;
	cJSON * cpu_sex;
	cJSON * u;

    cJSON_ArrayForEach(u, user_array) {
        proc = cJSON_GetObjectItem(u, "tot_processors_used");
        cpu_sex = cJSON_GetObjectItem(u, "cpu_seconds_used");
        ret += proc->valuedouble * cpu_sex->valuedouble;
    }
    cJSON_Delete(user_array);
    return ret;
}

double U_norm(const char * name) {
    double tot = U_tot();
    return tot > 0.0 ? U_user(name) / tot : 0.0;
}
