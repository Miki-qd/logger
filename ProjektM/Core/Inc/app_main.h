#ifndef APP_MAIN_H
#define APP_MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

// Te funkcje będą widoczne dla głównego pliku main.c
void app_main_setup(void);
void app_main_loop(void);

#ifdef __cplusplus
}
#endif

#endif // APP_MAIN_H