#ifndef DXX_ROUTE_CONFIRMATION_RESULT_H
#define DXX_ROUTE_CONFIRMATION_RESULT_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void route_confirmation_capture_start_member(void);
void route_confirmation_record_score_advance(void);

int route_confirmation_write_json(const char *path, const char *mission,
                                  int level, char *error,
                                  size_t error_size);

#ifdef __cplusplus
}
#endif

#endif
