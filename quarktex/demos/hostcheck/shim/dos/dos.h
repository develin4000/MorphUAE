#pragma once
#define SIGBREAKF_CTRL_C (1<<12)
#define RETURN_OK 0
#define RETURN_FAIL 20
struct DateStamp { long ds_Days, ds_Minute, ds_Tick; };
