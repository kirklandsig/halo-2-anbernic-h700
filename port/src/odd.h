/* odd.c */
#ifndef H2_ODD_H
#define H2_ODD_H
/* in the handler of a fault at that address: 1 if the access has been done and the program may go on */
int h2_odd_access(void *context, void const *fault);
#endif
