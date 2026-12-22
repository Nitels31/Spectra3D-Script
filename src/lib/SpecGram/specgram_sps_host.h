// C interface for hosts that run scripts through the raw VM API (spsc.exe).
#ifndef SPECG_RAM_SPS_HOST_H
#define SPECG_RAM_SPS_HOST_H

#ifdef __cplusplus
extern "C" {
#endif

// Registers the "specgram" module on an existing VM before compilation.
// Returns an opaque handle for specgram_sps_unregister_vm().
void* specgram_sps_register_vm(void* vm);
void  specgram_sps_unregister_vm(void* handle);

// True while at least one bot created by the script exists.
int  specgram_sps_has_bots(void);
// Stops all bots and waits for running handlers to finish.
void specgram_sps_shutdown(void);
// Returns 1 once when the timer set by specgram.restart("<time>") expired.
int  specgram_sps_restart_due(void);

#ifdef __cplusplus
}
#endif

#endif /* SPECG_RAM_SPS_HOST_H */
