# From Zero to Your First Real-Time App on QNX 8.0 (QEMU)

**What you will build:** a small patient vital-signs monitor that runs on
real QNX 8.0 inside QEMU. A sensor thread sends heart rate, SpO2, and
temperature samples to a monitor thread using QNX native message passing.
The monitor runs at a real-time priority, watches for late data and
out-of-range values, and raises alarms.

**What you will learn:**

- How to get a free QNX 8.0 development setup (license, tools, BSP)
- How to build a bootable QNX image and run it in QEMU
- How QNX message passing (`ChannelCreate` / `MsgSend` / `MsgReceive`)
  works in practice
- How real-time scheduling (`SCHED_FIFO`) helps a monitor thread notice
  problems on time

**Time needed:** about 1–2 hours, most of it downloading and installing.
The actual coding takes minutes.

**Companion files:** this tutorial lives in the same repository as the
finished program — `vital.c` (the full source) and `README.md` (build and
run instructions). The repository is at
https://github.com/jekisihabudin/qnx-vital-monitor

---

## Step 0 — Prerequisites

- A Linux x86_64 host (this tutorial was tested on Debian/Ubuntu).
- About 10 GB of free disk space (the SDK is about 3.7 GB installed,
  plus downloads and the VM image).
- An internet connection.
- A terminal. No QNX experience is needed — if you can write basic C,
  you can follow this.

---

## Step 1 — Create a free myQNX account and get a free license

QNX 8.0 for learning and hobby projects is free through the
**QNX Everywhere** program. You need two things: an account and a license.

1. Go to https://qnx.com/getqnx and create a free myQNX account.
2. In your myQNX account dashboard, request the free
   **QNX SDP 8.0 Perpetual Developer License, Non-Commercial (Single-User)**.
   This is the "QNX Everywhere" license. It costs nothing.
3. After the license is deployed, the dashboard shows your license key.
   **Write the key down and keep it somewhere safe** — you will need it
   in the next step. (Never post the key publicly or commit it to a
   repository.)

> **Watch out — required field:** the myQNX registration form has a
> required **Company / Organization** field. If you do not have a
> company, just type `Personal`. Leaving it empty makes the form do
> nothing when you click Create, with no clear error message.

---

## Step 2 — Install QNX Software Center and the SDP 8.0

The QNX Software Center is the tool that downloads and installs the
QNX Software Development Platform (SDP).

1. From your myQNX account dashboard, download
   **QNX Software Center 2.0.4 for Linux** and install it. In this
   tutorial the install location is `~/qnx/qnxsoftwarecenter`.
2. Activate your license key with the command-line tool:

   ```sh
   cd ~/qnx/qnxsoftwarecenter
   ./qnxsoftwarecenter_clt -addLicenseKey <YOUR-LICENSE-KEY>
   ```

   Replace `<YOUR-LICENSE-KEY>` with the key from Step 1. The command
   can take a minute or two on a slow connection — let it finish.
   If it reports that the key is "not activated", wait a few minutes
   and try again.

3. Open the Software Center and install the following into a folder
   such as `~/qnx800`:
   - **QNX SDP 8.0 baseline** (`com.qnx.qnx800`, version 8.0.0.00141)
   - **x86_64 BSP** (`com.qnx.qnx800.bsp.hw.x86_64`, version 0.5.0.00836)

   The download and install take a while (in our run: about 9 minutes
   for the baseline and about 3 minutes for the BSP). The result is
   about 3.7 GB and looks like this:

   ```text
   ~/qnx800/
   ├── bsp/
   ├── host/
   ├── target/
   └── qnxsdp-env.sh
   ```

   `qnxsdp-env.sh` is the environment script you will source before
   compiling anything for QNX.

> **Warning — license file location:** the activated license lives in
> `~/.qnx/license/` (on some systems `/root/.qnx/license/`). That
> directory can disappear if the machine or container restarts. If the
> compiler later complains that you have no valid license, do not
> reinstall anything — just run the `-addLicenseKey` command from
> Step 2 again, then recompile.

---

## Step 3 — Install QEMU

We run QNX inside QEMU, so no physical hardware is needed.

```sh
sudo apt update
sudo apt install -y qemu-system-x86
```

Check the version:

```sh
qemu-system-x86_64 --version
```

This tutorial was tested with QEMU emulator version 8.2.2.

> **Note:** this machine has no `/dev/kvm`, so QEMU runs in pure
> emulation mode. It is slower, but a small 512 MB QNX guest boots
> and runs fine.

---

## Step 4 — Build a bootable QNX image with mkqnximage

`mkqnximage` is the official QNX tool that builds a bootable image
for QEMU. It ships with the SDP.

1. Create a directory for your image project and build the image:

   ```sh
   mkdir -p ~/workspace/qnx-vm
   cd ~/workspace/qnx-vm
   . /home/hatch/qnx800/qnxsdp-env.sh
   mkqnximage --type=qemu --build --noprompt
   ```

   (Adjust the path to `qnxsdp-env.sh` if you installed the SDP
   somewhere else.) The build produces, among other files:

   ```text
   output/
   ├── disk-qemu        # raw disk image (~157 MB)
   ├── disk-qemu.vmdk   # small descriptor file
   └── ifs.bin          # boot image (~11 MB)
   ```

2. Boot it with QEMU directly, using this exact command:

   ```sh
   qemu-system-x86_64 -smp 2 --cpu max -m 512M \
     -drive file=output/disk-qemu,format=raw,if=ide,id=drv0 \
     -netdev user,id=net0,hostfwd=tcp::2222-:22 \
     -device virtio-net-pci,netdev=net0,mac=52:54:00:de:bc:dc \
     -pidfile output/qemu.pid -nographic \
     -kernel output/ifs.bin -serial mon:stdio \
     -object rng-random,filename=/dev/urandom,id=rng0 \
     -device virtio-rng-pci,rng=rng0
   ```

   After a few seconds you should see the QNX startup messages and
   finally a login prompt:

   ```text
   QNX noname 8.0.0 2026/10/30-09:10:05EDT x86pc x86_64
   login:
   ```

   Stop QEMU with `Ctrl-A` then `x` in the terminal (the serial
   console is attached to your terminal).

### Why `-kernel` and not disk boot?

`ifs.bin` contains a **multiboot header**, so QEMU can load it
directly with `-kernel`. Booting from the disk image instead reaches
the `QNX v1.2d Boot Loader:` prompt and then stalls. Always boot
with `-kernel output/ifs.bin`.

### Why not `mkqnximage --run`?

The `--run` helper expects bridged networking and fails with
`Cannot find brctl` if the `bridge-utils` setup is missing. The
direct QEMU command above uses **user networking** (`-netdev user`),
which needs no bridge and no extra setup, so just use it.

---

## Step 5 — Hello world on QNX

Now prove the whole chain works: write a tiny program, compile it
with the QNX compiler, put it into the image, and see it run.

1. Write `hello.c`:

   ```c
   #include <stdio.h>

   int main(void) {
       printf("Hello from QNX 8.0!\n");
       return 0;
   }
   ```

2. Compile it for QNX x86-64. First source the environment script,
   then use `qcc` (the QNX compiler driver):

   ```sh
   . /home/hatch/qnx800/qnxsdp-env.sh
   qcc -Vgcc_ntox86_64 -o hello hello.c
   ```

   Check the result with `file hello` — it should say
   `ELF 64-bit LSB ... x86-64 ... dynamically linked, interpreter
   /usr/lib/ldqnx-64.so.2`. That is a QNX binary, not a Linux one.

3. Add the binary to the boot image. `mkqnximage` lets you inject
   extra files and startup commands through *snippets* in
   `local/snippets/`. Append one line to `ifs_files.custom`:

   ```sh
   echo 'hello=/home/hatch/workspace/qnx-hello/hello' >> local/snippets/ifs_files.custom
   ```

   (Use the real path to your compiled `hello` binary.) This copies
   the file into the image filesystem at `/proc/boot/hello`.

4. Run it automatically at the end of startup by appending to
   `post_start.custom`:

   ```sh
   printf '\necho "=== HELLO TEST ==="\n/proc/boot/hello\necho "=== HELLO DONE ==="\n' >> local/snippets/post_start.custom
   ```

5. Rebuild the image and boot it again:

   ```sh
   mkqnximage --type=qemu --build --noprompt
   qemu-system-x86_64 -smp 2 --cpu max -m 512M \
     -drive file=output/disk-qemu,format=raw,if=ide,id=drv0 \
     -netdev user,id=net0,hostfwd=tcp::2222-:22 \
     -device virtio-net-pci,netdev=net0,mac=52:54:00:de:bc:dc \
     -pidfile output/qemu.pid -nographic \
     -kernel output/ifs.bin -serial mon:stdio \
     -object rng-random,filename=/dev/urandom,id=rng0 \
     -device virtio-rng-pci,rng=rng0
   ```

6. In the serial output you should see:

   ```text
   === HELLO TEST ===
   Hello from QNX 8.0!
   === HELLO DONE ===
   ```

   Congratulations — you just ran your own program on QNX 8.0.

> **Do not hand-build the boot image with `mkifs`:** a hand-written
> `mkifs` image built without the right options has no multiboot
> header, so QEMU's `-kernel` hangs at `Booting from ROM..`.
> `mkqnximage` builds a correct image for you.

---

## Step 6 — The Vital Monitor: your first real-time app

Hello world proves the toolchain. Now build something that actually
uses QNX: a patient vital-signs monitor. The full source is `vital.c`
in this repository.

### The idea

Imagine a bedside monitor in a hospital. A sensor measures the
patient; a monitor watches the numbers and sounds an alarm if
something is wrong or if the sensor goes silent. That "goes silent"
case is exactly where a real-time operating system matters: the
monitor must notice a missing sample *on time*, every time.

### Architecture

Two threads in one program talk through a QNX **channel** — the
native QNX inter-process communication (IPC) primitive:

```text
sensor thread ──MsgSend──▶ channel ──MsgReceive──▶ monitor thread
                                                     (SCHED_FIFO,
                                                      priority 21)
                                  ▲
                                  │ MsgReply (immediate ack)
                                  └─────────────────────────────
```

- **Sensor thread** — every 200 ms it builds one sample (heart rate,
  SpO2, body temperature, timestamp, sequence number) and sends it
  with `MsgSend()`. It connects to the channel with `ConnectAttach()`.
- **Monitor thread** — it runs at **real-time priority 21** using
  `SCHED_FIFO` (set with `pthread_attr_setschedpolicy()` and
  `PTHREAD_EXPLICIT_SCHED`), above normal threads, so it wakes up on
  time. It receives samples with `MsgReceive()` and answers each one
  immediately with `MsgReply()`, which lets the sensor keep its
  200 ms rhythm.
- For every sample the monitor checks two things:
  1. **Values against normal ranges** — heart rate 60–100 bpm,
     SpO2 95–100%, temperature 36.0–37.5 °C. Anything outside raises
     an **out-of-range ALARM**.
  2. **The gap between samples** — if no sample arrives for more than
     500 ms, it raises a **late-data ALARM**.

### The demo you can see

The program deliberately shows off both alarms in its ~10 second run:

1. About 5 seconds of normal data (samples 1–25).
2. The sensor **stalls for 1.5 seconds** (simulated dropout). The
   monitor notices after 500 ms and prints a late-data alarm, then
   prints `RECOVERED` when data flows again.
3. Sample 30 is deliberately out of range — heart rate 125, SpO2 93%,
   temperature 38.2 °C — to show the range alarm.
4. The program finishes with a summary and exits cleanly.

### The one gotcha: `TimerTimeout()` takes nanoseconds

The monitor detects a silent sensor by arming a timeout on every
`MsgReceive()`:

```c
_Uint64t nsec = (_Uint64t)LATE_LIMIT_MS * 1000000ULL;
TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_RECEIVE,
             NULL, &nsec, NULL);
```

**Important:** in QNX 8.0, `TimerTimeout()` takes the timeout as
**nanoseconds in a `_Uint64t`**, not as a `struct timespec *`.
Passing a `timespec` compiles with only a warning — but the timeout
silently becomes 0 ns, so every receive times out immediately. If
your monitor alarms constantly from the very first sample, this is
almost certainly the bug.

### Build and run it

1. Compile it the same way as hello world:

   ```sh
   . /home/hatch/qnx800/qnxsdp-env.sh
   qcc -Vgcc_ntox86_64 -o vital vital.c
   ```

   The build should be clean, with no warnings.

2. Add it to the image and run it at startup, exactly like
   hello world:

   ```sh
   echo 'vital=/home/hatch/workspace/qnx-vital/vital' >> local/snippets/ifs_files.custom
   printf '\necho "=== VITAL MONITOR ==="\n/proc/boot/vital\necho "=== VITAL DONE ==="\n' >> local/snippets/post_start.custom
   ```

3. Rebuild the image and boot it:

   ```sh
   mkqnximage --type=qemu --build --noprompt
   qemu-system-x86_64 -smp 2 --cpu max -m 512M \
     -drive file=output/disk-qemu,format=raw,if=ide,id=drv0 \
     -netdev user,id=net0,hostfwd=tcp::2222-:22 \
     -device virtio-net-pci,netdev=net0,mac=52:54:00:de:bc:dc \
     -pidfile output/qemu.pid -nographic \
     -kernel output/ifs.bin -serial mon:stdio \
     -object rng-random,filename=/dev/urandom,id=rng0 \
     -device virtio-rng-pci,rng=rng0
   ```

---

## Step 7 — Expected output

This is real output from a test run of the program inside QNX 8.0
in QEMU. Your numbers will look the same (the sample values are
deterministic):

```text
=== VITAL MONITOR ===
[MONITOR] seq=1   OK  gap=1ms
[SENSOR] seq=1   HR= 75 SpO2=98% T=36.5C sent
[MONITOR] seq=2   OK  gap=207ms
[SENSOR] seq=2   HR= 82 SpO2=99% T=36.6C sent
...
[SENSOR] seq=25  HR= 68 SpO2=98% T=36.8C sent
[SENSOR] *** SIMULATED DROPOUT: sensor stalled for 1500ms ***
[MONITOR] ALARM: no data for 503ms! (limit 500ms)
[SENSOR] *** sensor back online ***
[MONITOR] RECOVERED: data flowing again after 1705ms gap
[SENSOR] seq=26  HR= 75 SpO2=99% T=36.9C sent
...
[MONITOR] ALARM: seq=30 out of range: HR=125 (normal 60-100) SpO2=93% (normal 95-100) T=38.2C (normal 36.0-37.5)
[SENSOR] seq=30  HR=125 SpO2=93% T=38.2C sent
...
========================================
Vital Monitor finished.
Samples received    : 42
Late-data alarms    : 1
Out-of-range alarms : 1
Total alarms        : 2
========================================
=== VITAL DONE ===
```

After that, QNX finishes starting up and shows the login prompt:

```text
QNX noname 8.0.0 2026/10/30-09:10:05EDT x86pc x86_64
login:
```

If you see this, everything worked: **42 samples received, 1
late-data alarm, 1 out-of-range alarm, 2 alarms total.**

---

## Troubleshooting

| Problem | What to do |
|---|---|
| `qcc` says you have no valid license | The license file in `~/.qnx/license/` was lost (for example after a restart). Re-run `./qnxsoftwarecenter_clt -addLicenseKey <YOUR-LICENSE-KEY>` from Step 2, then compile again. No reinstall needed. |
| `mkqnximage --run` fails with `Cannot find brctl` | The runner wants bridged networking. Ignore `--run` and boot with the direct QEMU command from Step 4 (user networking needs no bridge). |
| SSH to the guest fails with "Connection reset by peer" | Known issue in this setup; the guest's sshd does not accept the forwarded connection. Use the **serial console** (`-serial mon:stdio`) instead — it shows all program output. Do not block your project on SSH. |
| A `Memory fault (core dumped)` message appears during boot, right after "Starting sshd" | It appears on every boot in this setup, and the boot still completes normally to the login prompt. It is safe to ignore for this tutorial. |
| QEMU hangs at `Booting from ROM..` | The boot image has no multiboot header — this happens with a hand-built `mkifs` image. Use `mkqnximage` to build the image and boot with `-kernel output/ifs.bin`. |
| Booting from the disk stalls at `QNX v1.2d Boot Loader:` | Do not boot from the disk image. Always use `-kernel output/ifs.bin` as in Step 4. |
| The monitor alarms constantly from the first sample | You passed a `struct timespec` to `TimerTimeout()`. It needs nanoseconds in a `_Uint64t` — see the gotcha in Step 6. |
| `mkqnximage --build` fails saying the image directory is not empty | The build expects an empty directory. Move any log files you created inside the image directory somewhere else and run the build again. |

---

## What you learned

- **Free QNX 8.0 setup:** myQNX account, QNX Everywhere license,
  Software Center, SDP 8.0 baseline + x86_64 BSP.
- **Booting QNX in QEMU:** `mkqnximage` builds the image,
  `-kernel output/ifs.bin` boots it, the serial console is your
  window into the guest.
- **QNX message passing:** a channel, `MsgSend` / `MsgReceive` /
  `MsgReply` — the send blocks until the receiver replies, so the
  two threads stay in step without a shared queue.
- **Real-time scheduling:** `SCHED_FIFO` at priority 21 makes sure
  the monitor wakes up on time to notice a late sample.
- **Timeouts that actually detect silence:** `TimerTimeout()` on
  `MsgReceive()` turns "no data" into an event you can alarm on.

## Try next

- **Change the alarm limits** in `vital.c` (`HR_MIN`/`HR_MAX`,
  `LATE_LIMIT_MS`) and watch the summary change.
- **Add a second sensor** — a second thread sending on its own
  channel, or the same channel with a different message type.
- **Raise the monitor priority** or lower the sensor priority and
  see how the timing changes under load.
- **Log to a file** instead of the console, then read the file back
  from the mounted disk image.
- **Try a different BSP** — the same program compiles unchanged for
  any QNX 8.0 target; only the `-V` flag to `qcc` changes.
