#ifndef DA_H
#define DA_H
#include <stdlib.h>

struct da_meta {
	int len;
	int cap;
	int elem_size;
};

#define CREATE_DA(type,label) struct da_##label { struct da_meta meta; type * arr; };
#define da_init(a)\
	a.meta.len = 0;\
	a.meta.cap = 8;\
	a.meta.elem_size = sizeof(*a.arr);\
	a.arr = malloc(a.meta.elem_size * a.meta.cap)
#define da_append(a,elem)\
	if(a.meta.len >= a.meta.cap){\
		a.meta.cap *= 2;\
		a.arr = realloc(a.arr, a.meta.elem_size * a.meta.cap);\
	}\
	a.arr[a.meta.len++] = elem

#endif // DA_H
