#include "config.h"
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <dirent.h>
#include <regex.h>

struct da_token tokenize(void){
	struct da_token res = {0}; da_init(res);

	FILE* file = fopen("glooprc", "r");
	if(file == NULL){
		perror("fopen");
		return res;
	}

	fseek(file, 0, SEEK_END);
	int buflen = ftell(file);
	fseek(file, 0, SEEK_SET);
	char buffer[buflen+1];
	fread(buffer, 1, buflen, file);
	buffer[buflen] = '\0';
	fclose(file);

#define new_tok(toktype)\
		struct token tok = {\
			.type = toktype,\
			.str = {.len = i-start, .arr = malloc(i-start+1) }\
		};\
		strncpy(tok.str.arr, buffer+start, tok.str.len);\
		tok.str.arr[tok.str.len] = '\0';\
		da_append(res,tok);
	
	int start = 0;
	int in_run = 0;

	for(int i = 0; i < buflen; i++){
		if(buffer[start] == '\t'){ start++; continue; }

		if(buffer[i] == '\t'){ continue; }
		if(buffer[i] == '#'){
			while(buffer[i] != '\n'){
				i++;
			}
		}
		else if(buffer[i] == '['){
			start = i;
			new_tok(TT_EXP_START);
		}
		else if(isalnum(buffer[i]) || ispunct(buffer[i])){
			if( (i-1 > 0 && (buffer[i-1] == '\t' || buffer[i-1] == '\n') && (buffer[i] == '+' || buffer[i] == '-'))
			||  (i == 0 && (buffer[i] == '+' || buffer[i] == '-'))){
				goto run_token_gen;
			}
			start = i;
			while(!isspace(buffer[i])){
				i++;
			}

			if(buffer[i-1] == ']'){
				i--;
			}

			new_tok(buffer[start] == '$' ? TT_VAR : TT_IDENT);
			
			if(buffer[i] == ']'){
				start = i;
				new_tok(TT_EXP_END);
				i++;
			}
		}
		else if((buffer[i] == '-' || buffer[i] == '+')
				 && ((i-1 >= 0 && (buffer[i-1] == '\n' || buffer[i-1] == '\t')) || i == 0)){
run_token_gen:
			start = i;
			enum token_type t = buffer[i] == '-' ? TT_RUN_SILENT : TT_RUN_NOISY;
			i++;
			new_tok(t);
			i--;
			in_run = 1;
		}

		if(buffer[i] == '\n' && in_run){
			start = i;
			i++;
			new_tok(TT_NEWLINE);
			i--;
		}
	}

#undef new_tok

	return res;
}

const char* ttstr(enum token_type t){
	switch(t){
		case TT_VAR: return "<var>";
		case TT_RUN_SILENT: return "<run w/o stdout>";
		case TT_RUN_NOISY: return "<run w/ stdout>";
		case TT_EXP_START: return "<start expansion>";
		case TT_EXP_END: return "<end expansion>";
		case TT_IDENT: return "<identifier>";
		case TT_NEWLINE: return "<newline>";
	}

	return "<unknown>";
}

struct variable* find_var(struct da_var vars, string name){
	for(int i = 0; i < vars.meta.len; i++){
		if(strncmp(name.arr, vars.arr[i].name.arr, name.len) == 0){
			return &vars.arr[i];
		}
	}

	return NULL;
}

#define match(s) else if(strncmp(tokens.arr[(*i)].str.arr, s, tokens.arr[(*i)].str.len) == 0)
struct da_string expand(struct da_token tokens, int* i, struct da_var vars, string iter_name, int iter){
	struct da_string res = {0}; da_init(res);

	(*i)++;
	if(0){}
	match("arr"){ // takes all "args" and spits them out in order
		(*i)++;
		while(tokens.arr[(*i)].type != TT_EXP_END){
			da_append(res, tokens.arr[(*i)].str);
			(*i)++;
		}
	}
	match("glob"){ // get files through regex filtering (POSIX formatting)
		(*i)++;
		string ls_results = {.len = 0, .arr = calloc(8, 1)};
		int cap = 8;
		DIR* dir = opendir(".");
		if(dir == NULL){
			perror("open current dir");
			goto end_glob;
		}

		struct dirent* dirres = readdir(dir);
		while(dirres != NULL){
			if(strlen(dirres->d_name) > 1){
				while((int)strlen(ls_results.arr) + (int)strlen(dirres->d_name) + 1 >= cap){
					cap *= 2;
					ls_results.arr = realloc(ls_results.arr, cap);
				}
				strcat(ls_results.arr, "\n");
				strcat(ls_results.arr, dirres->d_name);
			}

			dirres = readdir(dir);
		}

		regex_t reg;
		int ret = regcomp(&reg, tokens.arr[(*i)].str.arr, REG_ICASE | REG_EXTENDED | REG_NEWLINE);
		if(ret){
			fprintf(stderr, "\x1b[0;31m[err]\x1b[0m failed to compile regex: %d\n", ret);
			goto end_glob;
		}
		ret = 0;

		char* s = ls_results.arr;
		regmatch_t match;

		regoff_t len;

		for(;;){
			if(regexec(&reg, s, 1, &match, 0)){ break; }

			len = match.rm_eo - match.rm_so;

			string m = {0};
			m.len = len;
			m.arr = calloc(len+1, 1);
			strncpy(m.arr, s + match.rm_so, len);

			da_append(res,m);

			s += match.rm_eo;
		}

end_glob:
		regfree(&reg);
		free(ls_results.arr);
	}
	match("baserep"){ // creates a new list where every path in arg1 is in the form arg2 with % as the basename (i.e <base>.ext)
		(*i)++;
		struct da_string vals = {0};
		int is_iterator_var = 0;

		if(tokens.arr[(*i)].type == TT_VAR){
			struct variable* v = find_var(vars, tokens.arr[(*i)].str);
			if(v == NULL){
				fprintf(stderr, "\x1b[0;31m[err]\x1b[0m unknown variable: '%s'\n", tokens.arr[(*i)].str.arr);
				goto expand_err;
			}

			if(strncmp(v->name.arr, iter_name.arr, iter_name.len) == 0){
				is_iterator_var = 1;
				da_init(vals);
				string s = {.arr = malloc(v->values.arr[iter].len+1), .len = v->values.arr[iter].len };
				strncpy(s.arr, v->values.arr[iter].arr, s.len);
				da_append(vals,s);
			}
			else{
				vals = v->values;
			}
		}
		else if(tokens.arr[(*i)].type == TT_EXP_START){
			vals = expand(tokens, i, vars, iter_name, iter);
		}
		// NOTE: not advanced at all, stops at the last '.'
		struct da_string basenames = {0}; da_init(basenames);
		for(int j = 0; j < vals.meta.len; j++){
			int len = vals.arr[j].len;
			for(int k = vals.arr[j].len-1; k >= 0; k--){
				if(vals.arr[j].arr[k] == '.'){ break; }
				len--;
			}
			len--;
			string name = {0};
			name.len = len;
			name.arr = calloc(len+1, 1);
			strncpy(name.arr, vals.arr[j].arr, len);
			da_append(basenames,name);
		}
		(*i)++;

		// NOTE: not advanced at all, just literally slaps in the basename at the '%'
		for(int j = 0; j < basenames.meta.len; j++){
			// replacement name (arg2)
			struct da_char rep = {0}; da_init(rep);

			int holdoff = 0;
			for(int k = 0; k < tokens.arr[(*i)].str.len; k++){
				char c = tokens.arr[(*i)].str.arr[k];
				if(c == '%'){ holdoff = k+1; break; }
				da_append(rep,c);
			}
replace_percent:
			for(int k = 0; k < basenames.arr[j].len; k++){
				da_append(rep,basenames.arr[j].arr[k]);
			}
			for(int k = holdoff; k < tokens.arr[(*i)].str.len; k++){
				char c = tokens.arr[(*i)].str.arr[k];
				if(c == '%'){ holdoff = k+1; goto replace_percent; }
				da_append(rep,c);
			}

			string replaced = {0};
			replaced.len = rep.meta.len;
			replaced.arr = calloc(replaced.len+1, 1);
			strncpy(replaced.arr, rep.arr, replaced.len);
			da_append(res,replaced);

			free(rep.arr);
		}

		if(is_iterator_var){
			// vals was allocated to hold the iterator var, free that shit
			free(vals.arr[0].arr);
			free(vals.arr);
		}
	}
	else{
		fprintf(stderr, "\x1b[0;31m[err]\x1b[0m unknown expansion: '%s'\n", tokens.arr[(*i)].str.arr);
expand_err:
		for(int j = 0; j < res.meta.len; j++){
			free(res.arr[j].arr);
		}
		free(res.arr);
		res.arr = NULL;
		res.meta.len = 0;
	}

	return res;
}
#undef match

#define match(s) else if(strncmp(tokens.arr[i].str.arr, s, tokens.arr[i].str.len) == 0)
#define iter iter_stk.meta.len-1 >= 0 ? iter_stk.arr[iter_stk.meta.len-1] : -1

void config_run(void){
	struct da_token tokens = tokenize();

	struct da_var vars = {0}; da_init(vars);

	string iter_var_name = {.len = 2, .arr = calloc(3, 1) };
	strncpy(iter_var_name.arr, "$@", 3);

	struct da_int iter_stk = {0}; da_init(iter_stk);
	struct da_int ret_stk = {0}; da_init(ret_stk);
	struct da_int inloop_stk = {0}; da_init(inloop_stk);
	struct da_multistring iter_list = {0}; da_init(iter_list);

	int scope = 0;

	for(int i = 0; i < tokens.meta.len; i++){
		if(tokens.arr[i].type == TT_IDENT){
			if(0){}
			match("req"){
				i++;

				if(0){}
				match("dir"){
					i++;
					DIR* dir = opendir(tokens.arr[i].str.arr);
					if(dir){ closedir(dir); } // exists, no worries
					else if(errno == ENOENT){ // non-exist, go create
						mkdir(tokens.arr[i].str.arr, S_IRWXU | S_IRWXG | S_IROTH | S_IXOTH);
					}
					else{
						fprintf(stderr, "\x1b[0;31m[err]\x1b[0m req dir: %s\n", strerror(errno));
					}
				}
				else{
					fprintf(stderr, "\x1b[0;31m[err]\x1b[0m req: no subcommand '%s'\n", tokens.arr[i].str.arr);
					break;
				}
			}
			match("if"){
				// generate conditionals in groups of 3 (checking the 4th for an "or" or "and")
				int final_condition = 0;
				for(;;) {
					i++;
					struct da_string lhs = {0};
					if(tokens.arr[i].type == TT_EXP_START){
						lhs = expand(tokens, &i, vars, iter_var_name, iter);
					}
					else if(tokens.arr[i].type == TT_VAR){
						struct variable* var = find_var(vars, tokens.arr[i].str);
						if(var == NULL){
							fprintf(stderr, "\x1b[0;31m[err]\x1b[0m unknown var '%s'\n", tokens.arr[i].str.arr);
							break;
						}
						lhs = var->values;
					}
					else{
						fprintf(stderr, "\x1b[0;31m[err]\x1b[0m unknown if lhs '%s'\n", ttstr(tokens.arr[i].type));
					}

					i++;
					string op = tokens.arr[i].str;

					i++;
					struct da_string rhs = {0};
					if(tokens.arr[i].type == TT_EXP_START){
						rhs = expand(tokens, &i, vars, iter_var_name, iter);
					}
					else if(tokens.arr[i].type == TT_VAR){
						struct variable* var = find_var(vars, tokens.arr[i].str);
						if(var == NULL){
							fprintf(stderr, "\x1b[0;31m[err]\x1b[0m unknown var '%s'\n", tokens.arr[i].str.arr);
							break;
						}
						rhs = var->values;
					}
					else{
						fprintf(stderr, "\x1b[0;31m[err]\x1b[0m unknown if rhs '%s'\n", ttstr(tokens.arr[i].type));
					}

					int cond = 0;

					if(strncmp(op.arr, "older", 5) == 0){
						// TODO implmenet older check
						struct da_int lhs_ages; da_init(lhs_ages);
						struct da_int rhs_ages; da_init(rhs_ages);
					}
					else{
						fprintf(stderr, "\x1b[0;31m[err]\x1b[0m unknown operator '%s'\n", op.arr);
					}
					
					i++;
					if(strncmp(tokens.arr[i].str.arr, "or", 2) == 0){
						final_condition = final_condition || cond;
						continue;
					}
					else if(strncmp(tokens.arr[i].str.arr, "and", 3) == 0){
						final_condition = final_condition && cond ;
						continue;
					}
					break;
				}
				i--;

				if(final_condition){
					da_append(inloop_stk, 0);
				}
				else{
					while(tokens.arr[i].type != TT_IDENT && strncmp(tokens.arr[i].str.arr, "end", 3)){ i++; }
				}
			}
			match("set"){
				struct variable v = {0};
				v.name = tokens.arr[i+1].str;
				da_init(v.values);
				if(tokens.arr[i+2].type == TT_EXP_START){
					i += 2;
					struct da_string s = expand(tokens, &i, vars, iter_var_name, iter);
					if(s.arr == NULL){ break; }
					for(int j = 0; j < s.meta.len; j++){
						string str = {.len = s.arr[j].len, .arr = calloc(s.arr[j].len, 1) };
						strncpy(str.arr, s.arr[j].arr, str.len);
						da_append(v.values, str);
					}
				}
				else{
					string s = {.len = tokens.arr[i+2].str.len, .arr = calloc(tokens.arr[i+2].str.len, 1) };
					strncpy(s.arr, tokens.arr[i+2].str.arr, s.len);
					da_append(v.values, s);
				}
				v.scope = scope;

				struct variable* existing = find_var(vars, v.name);
				if(existing != NULL){
					// var already exists, modify current
					if(v.scope != existing->scope){
						fprintf(stderr, "\x1b[0;33m[warn]\x1b[0m modifying var '%s' which exists in different scope\n", v.name.arr);
					}
					
					for(int j = 0; j < existing->values.meta.len; j++){
						free(existing->values.arr[j].arr);
					}
					free(existing->values.arr);
					existing->values = v.values;
				}
				else{
					// var doesn't exist, add it
					da_append(vars, v);
				}
			}
			match("foreach"){
				scope++;
				if(tokens.arr[i+1].type == TT_EXP_START){
					i++;
					struct da_string s = expand(tokens, &i, vars, iter_var_name, iter);
					if(s.arr == NULL){ break; }
					da_append(iter_list, s);
					i++;
				}
				else if(tokens.arr[i+1].type == TT_VAR){
					struct variable* v = find_var(vars, tokens.arr[i+1].str);
					if(v == NULL){
						fprintf(stderr, "\x1b[0;31m[err]\x1b[0m failed to find variable '%s'\n", tokens.arr[i+1].str.arr);
						break;
					}
					struct da_string s = {0}; da_init(s);
					for(int i = 0; i < v->values.meta.len; i++){
						string str = {0};
						str.len = v->values.arr[i].len;
						str.arr = calloc(str.len+1, 1);
						strncpy(str.arr, v->values.arr[i].arr, str.len);
						da_append(s, str);
					}
					da_append(iter_list, s);
					i++;
				}
				else{
					fprintf(stderr, "\x1b[0;31m[err]\x1b[0m foreach expects expansion or variable not %s\n", ttstr(tokens.arr[i+1].type));
					break;
				}
				// i is on the first token past the foreach
				da_append(iter_stk, 0);
				da_append(ret_stk, i);
				da_append(inloop_stk, 1);

				// check for the iter_var and make/set it
				struct variable* v = find_var(vars, iter_var_name);
				if(v == NULL){
					struct variable iter_var = {
						.name = iter_var_name,
						.values = iter_list.arr[iter_list.meta.len-1]
					};
					da_append(vars, iter_var);
					v = &vars.arr[vars.meta.len-1];
				}
				v->values = iter_list.arr[iter_list.meta.len-1];
			}
			match("end"){
				if(inloop_stk.meta.len > 0 && inloop_stk.arr[inloop_stk.meta.len-1]){
					if(iter_stk.arr[iter_stk.meta.len-1]+1 < iter_list.arr[iter_list.meta.len-1].meta.len){
						// current iterator is less than the current iter_list, loop back
						i = ret_stk.arr[ret_stk.meta.len-1]-1;
						iter_stk.arr[iter_stk.meta.len-1]++;
					}
					else{
						// exit loop
						scope--;
						inloop_stk.meta.len--;
						ret_stk.meta.len--;
						iter_list.meta.len--;
						iter_stk.meta.len--;

						if(iter_stk.meta.len > 0){
							// update iter_var if still in some kind of loop
							struct variable* v = find_var(vars, iter_var_name);
							if(v == NULL){ fprintf(stderr, "\x1b[0;31m[err]\x1b[0m how in the hell are we in a loop without an iter var??\n"); break; }
							v->values = iter_list.arr[iter_list.meta.len-1];
						}
					}
				} // if inloop stack front is 1 (true)
				else{
					// if statement has handled it, ignore
					inloop_stk.meta.len--;
				}
			}
		} // if type == ident
		else if(tokens.arr[i].type == TT_RUN_NOISY
		|| tokens.arr[i].type == TT_RUN_SILENT){
			int silent = tokens.arr[i].type == TT_RUN_SILENT;
			struct da_char com = {0}; da_init(com);

			while(1){
				i++;
				if(tokens.arr[i].type == TT_NEWLINE){ break; }
				else if(tokens.arr[i].type == TT_IDENT){
					for(int j = 0; j < tokens.arr[i].str.len; j++){
						da_append(com,tokens.arr[i].str.arr[j]);
					}
					da_append(com, ' ');
				}
				else if(tokens.arr[i].type == TT_VAR){
					int is_iter_var = strncmp(tokens.arr[i].str.arr, iter_var_name.arr, iter_var_name.len) == 0;
					struct variable* v = find_var(vars, tokens.arr[i].str);
					if(v == NULL){ fprintf(stderr, "\x1b[0;31m[err]\x1b[0m var '%s' doesn't exist\n", tokens.arr[i].str.arr); goto failed_run; }
					
					if(is_iter_var){
						for(int k = 0; k < v->values.arr[iter_stk.arr[iter_stk.meta.len-1]].len; k++){
							da_append(com, v->values.arr[iter_stk.arr[iter_stk.meta.len-1]].arr[k]);
						}
						da_append(com, ' ');
					}
					else{
						for(int j = 0; j < v->values.meta.len; j++){
							for(int k = 0; k < v->values.arr[j].len; k++){
								da_append(com, v->values.arr[j].arr[k]);
							}
							da_append(com, ' ');
						}
					}
				}
				else if(tokens.arr[i].type == TT_EXP_START){
					struct da_string s = expand(tokens, &i, vars, iter_var_name, iter);
					if(s.arr == NULL){ break; }
					for(int j = 0; j < s.meta.len; j++){
						for(int k = 0; k < s.arr[j].len; k++){
							da_append(com, s.arr[j].arr[k]);
						}
						free(s.arr[j].arr);
						da_append(com, ' ');
					}
					free(s.arr);
				}
			}
			da_append(com, '\0');

			FILE* pipe = popen(com.arr, "r");
			if(!pipe){
				fprintf(stderr, "\x1b[0;31m[err]\x1b[0m failed to run '%s'\n", com.arr);
				free(com.arr);
				break;
			}

			if(!silent){
				while(1){
					int c = getc(pipe);
					if(c == EOF){ break; }
					printf("%c", c);
				}
			}

			pclose(pipe);

			free(com.arr);
		}
	}
failed_run:

#undef match
#undef req
#undef iter

	for(int i = 0; i < ret_stk.meta.len; i++){
		for(int j = 0; j < iter_list.arr[i].meta.len; j++){
			free(iter_list.arr[i].arr[j].arr);
		}
		free(iter_list.arr[i].arr);
	}
	free(iter_list.arr);
	free(ret_stk.arr);
	free(iter_stk.arr);

	for(int i = 0; i < vars.meta.len; i++){
		if(strncmp(vars.arr[i].name.arr, iter_var_name.arr, iter_var_name.len) == 0){ continue; }
		for(int j = 0; j < vars.arr[i].values.meta.len; j++){
			free(vars.arr[i].values.arr[j].arr);
		}

		free(vars.arr[i].values.arr);
	}
	free(vars.arr);

	for(int i = 0; i < tokens.meta.len; i++){
		free(tokens.arr[i].str.arr);
	}
	free(tokens.arr);
	free(iter_var_name.arr);
}
