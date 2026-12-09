/*
 * vital.c - Vital Monitor demo for QNX 8.0
 *
 * A small patient vital-signs monitor that shows off two QNX-specific
 * technologies:
 *   1. Native QNX message passing (ChannelCreate / MsgSend / MsgReceive)
 *      between a sensor thread and a monitor thread.
 *   2. Real-time scheduling: the monitor thread runs at SCHED_FIFO
 *      priority 21, above normal threads, so it can detect late data
 *      reliably.
 *
 * Behaviour (about 10 seconds total):
 *   - The sensor thread sends one sample every 200 ms
 *     (heart rate, SpO2, temperature, timestamp, sequence number).
 *   - The monitor thread receives each sample, checks it against the
 *     normal ranges, and checks the gap between samples.
 *   - After ~5 seconds of normal data the sensor stalls for ~1.5 s
 *     (simulated dropout). The monitor raises a LATE DATA alarm, then
 *     prints RECOVERED when data flows again.
 *   - One sample is deliberately out of range (HR 125, SpO2 93%,
 *     temperature 38.2 C) to demonstrate the range alarm.
 *   - The program exits cleanly with a summary of samples and alarms.
 *
 * Build:  qcc -Vgcc_ntox86_64 -o vital vital.c
 * Run:    ./vital
 */

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>
#include <sched.h>
#include <sys/neutrino.h>

/* Message types */
#define MSG_SAMPLE 1
#define MSG_DONE   2

/* Normal ranges for vital signs */
#define HR_MIN   60
#define HR_MAX   100
#define SPO2_MIN 95
#define SPO2_MAX 100
#define TEMP_MIN_C 36.0f
#define TEMP_MAX_C 37.5f

/* Timing (milliseconds) */
#define SAMPLE_PERIOD_MS 200   /* sensor sends every 200 ms */
#define LATE_LIMIT_MS    500   /* gap above this is a late-data alarm */
#define DROPOUT_MS       1500  /* simulated sensor stall */

/* Real-time priority of the monitor thread (default is 10) */
#define MONITOR_PRIORITY 21

/* One vital-signs sample sent from sensor to monitor */
typedef struct {
    int32_t  type;    /* MSG_SAMPLE or MSG_DONE */
    int32_t  seq;     /* sequence number */
    int32_t  hr;      /* heart rate, beats per minute */
    int32_t  spo2;    /* blood oxygen saturation, percent */
    float    temp;    /* body temperature, Celsius */
    uint64_t ts_ms;   /* sender timestamp, ms since program start */
} vital_msg_t;

static int      g_chid = -1;
static uint64_t g_start_ms = 0;

static int g_samples      = 0;
static int g_late_events  = 0;
static int g_range_alarms = 0;

static uint64_t ms_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000);
}

static uint64_t ms_since_start(void)
{
    return ms_now() - g_start_ms;
}

/* ------------------------------------------------------------------ */
/* Sensor thread: produces one sample every 200 ms and MsgSends it.   */
/* ------------------------------------------------------------------ */
static void send_sample(int coid, int seq)
{
    vital_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.type  = MSG_SAMPLE;
    msg.seq   = seq;
    if (seq == 30) {
        /* Deliberately out of range: tachycardia + low SpO2 + fever */
        msg.hr   = 125;
        msg.spo2 = 93;
        msg.temp = 38.2f;
    } else {
        /* Deterministic values inside the normal ranges */
        msg.hr   = 68 + (seq * 7) % 25;            /* 68..92 bpm */
        msg.spo2 = 97 + (seq % 3);                 /* 97..99 % */
        msg.temp = 36.4f + (float)(seq % 7) * 0.1f; /* 36.4..37.0 C */
    }
    msg.ts_ms = ms_since_start();

    int32_t reply = 0;
    if (MsgSend(coid, &msg, sizeof(msg), &reply, sizeof(reply)) == -1) {
        fprintf(stderr, "[SENSOR] MsgSend failed seq=%d: %s\n",
                seq, strerror(errno));
        return;
    }
    printf("[SENSOR] seq=%-3d HR=%3d SpO2=%2d%% T=%.1fC sent\n",
           seq, msg.hr, msg.spo2, msg.temp);
    fflush(stdout);
}

static void *sensor_thread(void *arg)
{
    (void)arg;
    int coid = ConnectAttach(0, 0, g_chid, _NTO_SIDE_CHANNEL, 0);
    if (coid == -1) {
        fprintf(stderr, "[SENSOR] ConnectAttach failed: %s\n",
                strerror(errno));
        return NULL;
    }

    int seq;
    for (seq = 1; seq <= 25; seq++) {
        send_sample(coid, seq);
        delay(SAMPLE_PERIOD_MS);
    }

    printf("[SENSOR] *** SIMULATED DROPOUT: sensor stalled for %dms ***\n",
           DROPOUT_MS);
    fflush(stdout);
    delay(DROPOUT_MS);
    printf("[SENSOR] *** sensor back online ***\n");
    fflush(stdout);

    for (seq = 26; seq <= 42; seq++) {
        send_sample(coid, seq);
        delay(SAMPLE_PERIOD_MS);
    }

    /* Tell the monitor we are done */
    vital_msg_t done;
    memset(&done, 0, sizeof(done));
    done.type  = MSG_DONE;
    done.ts_ms = ms_since_start();
    int32_t reply = 0;
    MsgSend(coid, &done, sizeof(done), &reply, sizeof(reply));
    ConnectDetach(coid);
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Monitor thread: real-time priority, MsgReceives samples, checks     */
/* ranges and gaps between samples, raises alarms.                    */
/* ------------------------------------------------------------------ */
static void *monitor_thread(void *arg)
{
    (void)arg;
    uint64_t last_rx_ms  = ms_since_start();
    int      late_active = 0;

    for (;;) {
        /* Arm a 500 ms timeout for this receive.
           NOTE: TimerTimeout takes the timeout as nanoseconds
           (uint64), NOT a struct timespec. */
        _Uint64t nsec = (_Uint64t)LATE_LIMIT_MS * 1000000ULL;
        TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_RECEIVE,
                     NULL, &nsec, NULL);

        vital_msg_t msg;
        struct _msg_info info;
        int rcvid = MsgReceive(g_chid, &msg, sizeof(msg), &info);
        if (rcvid == -1) {
            if (errno == ETIMEDOUT) {
                uint64_t now = ms_since_start();
                if (!late_active) {
                    printf("[MONITOR] ALARM: no data for %llums! (limit %dms)\n",
                           (unsigned long long)(now - last_rx_ms),
                           LATE_LIMIT_MS);
                    fflush(stdout);
                    g_late_events++;
                    late_active = 1;
                }
                continue;
            }
            fprintf(stderr, "[MONITOR] MsgReceive failed: %s\n",
                    strerror(errno));
            break;
        }

        /* Reply immediately so the sensor can keep its 200 ms rhythm */
        int32_t ack = 0;
        MsgReply(rcvid, EOK, &ack, sizeof(ack));

        uint64_t now = ms_since_start();
        if (msg.type == MSG_DONE)
            break;

        uint64_t gap = now - last_rx_ms;
        if (late_active) {
            printf("[MONITOR] RECOVERED: data flowing again after %llums gap\n",
                   (unsigned long long)gap);
            fflush(stdout);
            late_active = 0;
        }
        last_rx_ms = now;
        g_samples++;

        /* Range checks */
        int bad = 0;
        if (msg.hr < HR_MIN || msg.hr > HR_MAX)
            bad = 1;
        if (msg.spo2 < SPO2_MIN || msg.spo2 > SPO2_MAX)
            bad = 1;
        if (msg.temp < TEMP_MIN_C || msg.temp > TEMP_MAX_C)
            bad = 1;

        if (bad) {
            printf("[MONITOR] ALARM: seq=%d out of range: HR=%d (normal %d-%d) "
                   "SpO2=%d%% (normal %d-%d) T=%.1fC (normal %.1f-%.1f)\n",
                   msg.seq, msg.hr, HR_MIN, HR_MAX,
                   msg.spo2, SPO2_MIN, SPO2_MAX,
                   msg.temp, TEMP_MIN_C, TEMP_MAX_C);
            fflush(stdout);
            g_range_alarms++;
        } else {
            printf("[MONITOR] seq=%-3d OK  gap=%llums\n",
                   msg.seq, (unsigned long long)gap);
            fflush(stdout);
        }
    }
    return NULL;
}

int main(void)
{
    g_start_ms = ms_now();
    printf("=== Vital Monitor (QNX 8.0) ===\n");
    printf("Message passing: ChannelCreate + MsgSend / MsgReceive\n");
    printf("Monitor runs at real-time priority %d (SCHED_FIFO)\n",
           MONITOR_PRIORITY);
    fflush(stdout);

    g_chid = ChannelCreate(0);
    if (g_chid == -1) {
        fprintf(stderr, "ChannelCreate failed: %s\n", strerror(errno));
        return 1;
    }

    /* Monitor thread: explicit real-time scheduling (SCHED_FIFO, prio 21) */
    pthread_t mon_tid, sen_tid;
    pthread_attr_t attr;
    struct sched_param param;
    pthread_attr_init(&attr);
    pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&attr, SCHED_FIFO);
    param.sched_priority = MONITOR_PRIORITY;
    pthread_attr_setschedparam(&attr, &param);
    if (pthread_create(&mon_tid, &attr, monitor_thread, NULL) != 0) {
        fprintf(stderr,
                "[main] WARNING: could not start monitor at RT priority: %s\n"
                "        retrying with default scheduling.\n",
                strerror(errno));
        if (pthread_create(&mon_tid, NULL, monitor_thread, NULL) != 0) {
            fprintf(stderr, "Failed to create monitor thread: %s\n",
                    strerror(errno));
            return 1;
        }
    }
    pthread_attr_destroy(&attr);

    if (pthread_create(&sen_tid, NULL, sensor_thread, NULL) != 0) {
        fprintf(stderr, "Failed to create sensor thread: %s\n",
                strerror(errno));
        return 1;
    }

    pthread_join(sen_tid, NULL);
    pthread_join(mon_tid, NULL);

    ChannelDestroy(g_chid);

    printf("========================================\n");
    printf("Vital Monitor finished.\n");
    printf("Samples received    : %d\n", g_samples);
    printf("Late-data alarms    : %d\n", g_late_events);
    printf("Out-of-range alarms : %d\n", g_range_alarms);
    printf("Total alarms        : %d\n", g_late_events + g_range_alarms);
    printf("========================================\n");
    return 0;
}
