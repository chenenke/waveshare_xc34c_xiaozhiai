#pragma once
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Snapshot of the PLC data shown on the HMI.
 * Data layout agreed with the PLC program:
 *   VW0   demo value 1        (read)
 *   VW2   demo value 2        (read)
 *   IB0   digital inputs      (read)
 *   QB0   digital outputs     (read)
 *   MB0   markers             (read)
 *   VW10  setpoint            (read/write via +/-)
 *   V100.0 START command bit  (HMI pulse)
 *   V100.1 STOP  command bit  (HMI pulse)
 *   V101.0 HMI heartbeat      (HMI toggles every cycle; PLC watches timeout)
 */
typedef struct {
    bool connected;
    uint8_t ib0, qb0, mb0;
    int16_t vw0, vw2, vw10;
    uint32_t cycles;
    bool hb_state;
} plc_state_t;

void plc_start(void);
plc_state_t plc_get_state(void);

/* UI actions (queued, executed in the plc task) */
void plc_cmd_start(void);
void plc_cmd_stop(void);
void plc_cmd_setpoint_delta(int16_t delta);

#ifdef __cplusplus
}
#endif
