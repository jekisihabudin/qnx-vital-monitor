# Vital Monitor — QNX 8.0 Demo

A small patient vital-signs monitor that demonstrates two QNX-specific
technologies: **native QNX message passing** and **real-time scheduling**.

## What it does

Two threads talk through a QNX channel:

- **Sensor thread** — sends one vital-signs sample every 200 ms
  (heart rate, SpO2, body temperature, timestamp, sequence number)
  with `MsgSend()`.
- **Monitor thread** — runs at real-time priority 21 (`SCHED_FIFO`) and
  receives samples with `MsgReceive()`. For every sample it checks:
  - values against the normal ranges (HR 60–100 bpm, SpO2 95–100%,
    temperature 36.0–37.5 °C) → **out-of-range ALARM**;
  - the gap between samples (limit 500 ms) → **late-data ALARM**.

A simulated dropout makes the demo visible: after ~5 seconds of normal
data the sensor stalls for ~1.5 s, the monitor raises a late-data alarm,
then prints `RECOVERED` when data flows again. One sample is deliberately
out of range (HR 125, SpO2 93%, 38.2 °C) to show the range alarm.
The program runs for ~10 seconds and exits with a summary.

## Build

```sh
. /home/hatch/qnx800/qnxsdp-env.sh
qcc -Vgcc_ntox86_64 -o vital vital.c
```

## Run on QEMU (via mkqnximage)

Add the binary to the VM image and run it at the end of startup:

```sh
# in the mkqnximage directory (~/workspace/qnx-vm)
echo 'vital=/home/hatch/workspace/qnx-vital/vital' >> local/snippets/ifs_files.custom
printf '\n/proc/boot/vital\n' >> local/snippets/post_start.custom
mkqnximage --type=qemu --build --noprompt
```

Then boot the image with QEMU; the monitor output appears on the
serial console.

## Architecture

```
sensor thread ──MsgSend──▶ channel ──MsgReceive──▶ monitor thread (SCHED_FIFO, prio 21)
                                  ▲
                                  │ MsgReply (immediate ack)
                                  └─────────────────────────────
```

Why message passing instead of a shared queue? The channel is the QNX
native IPC primitive: the send blocks until the receiver replies, so
the sensor's 200 ms rhythm is enforced by the monitor, and the monitor
can use `TimerTimeout()` on `MsgReceive()` to detect a silent sensor —
something a plain shared-memory queue cannot do on its own. Running
the monitor at a real-time priority above normal threads guarantees it
wakes up in time to notice a late sample.
