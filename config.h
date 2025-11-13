#ifndef CONFIG_H
#define CONFIG_H
#include "da.h"

typedef struct string {
	char* arr;
	int len;
} string;

CREATE_DA(string, string);
CREATE_DA(struct da_string, multistring);

enum token_type {
	TT_VAR,
	TT_RUN_SILENT,
	TT_RUN_NOISY,
	TT_EXP_START,
	TT_EXP_END,
	TT_IDENT,
	TT_NEWLINE,
};

struct token {
	enum token_type type;
	string str;
};

CREATE_DA(struct token, token);

struct variable {
	string name;
	struct da_string values;
	int scope; // very basic scope checking
};

CREATE_DA(struct variable, var);
CREATE_DA(int, int);
CREATE_DA(char, char);

void config_run(void);

#endif // CONFIG_H
