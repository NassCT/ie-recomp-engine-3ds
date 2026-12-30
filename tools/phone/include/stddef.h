/* Minimal freestanding C declarations used by the generated phone module.
   These types are defined by Clang itself; no platform SDK header is shipped. */
#ifndef IE3_PHONE_STDDEF_H
#define IE3_PHONE_STDDEF_H
typedef __SIZE_TYPE__ size_t;
typedef __PTRDIFF_TYPE__ ptrdiff_t;
#define NULL ((void *)0)
#define offsetof(t, m) __builtin_offsetof(t, m)
#endif
