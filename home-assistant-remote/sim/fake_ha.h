// A Home Assistant with the home's five entities, answering on 127.0.0.1. Nothing in the real home hears it.
#pragma once
// Answers as the real one would, or with `*status` other than 200.
void fake_ha_answer(const char *path, const char *body, char *answer, int size, int *status);
void fake_ha_start(int port);
extern int fake_ha_delay_ms, fake_ha_status, fake_ha_silent;    // to play a slow, failing or dead one
extern int fake_ha_slow_ms;                                     // the side light's answer comes this late
extern int fake_ha_shift;                                       // seconds its clock runs ahead
extern char fake_ha_calls[4096];                                // each service called, a line each
void fake_ha_set(const char *entity, const char *line);
