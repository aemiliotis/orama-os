#ifndef WEB_H
#define WEB_H
extern int http_owner;                           /* 1 = browser, 2 = terminal */
void browser_go(const char *url);
#endif
