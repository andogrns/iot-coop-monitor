#pragma once
// Simulated (in-RAM) microSD backup for the demo ESP32 (which has no physical SD reader).
//
// Exposes the exact same `sdbackup` API, CSV record format, 512-byte sector alignment,
// remote Console command responses (SD_STATUS, SD_TAIL, SD_FLUSH, SD_EJECT, SD_MOUNT),
// and `state.health.sd` telemetry as production `sd_backup.h`, plus on-demand demo fault
// triggers so every SD dashboard feature and health alert can be showcased live.
#include <Arduino.h>
#include <time.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "dashboard_protocol.h"

namespace sdbackup {
constexpr size_t SECTOR = 512, BUF_BYTES = 4096, FLUSH_EARLY_BYTES = 1536;
constexpr size_t CARD_TAIL_BYTES = 4096;  // Retains the newest 4 KiB written to the virtual file for SD_TAIL.
constexpr uint32_t FLUSH_INTERVAL_MS = 60UL * 1000UL;  // Faster demo cadence (60 s vs 15 min in production).
constexpr uint32_t VIRTUAL_SPI_HZ = 4000000;
constexpr char DIR[] = "/coop";
constexpr char HEADER[] =
    "type,utc,uptime_s,seq,mq_raw,mq_adc_mv,mq_ratio,threshold_mv,aht_c,rh_pct,bmp_c,pressure_hpa,config_rev,status_or_message\n";

enum class State : uint8_t { Disabled, Absent, Ok, Error };
inline const char *stateName(State s) {
  switch (s) {
    case State::Ok: return "ok";
    case State::Absent: return "absent";
    case State::Error: return "error";
    default: return "disabled";
  }
}

struct Status {
  State state = State::Absent;
  uint32_t fileBytes = 0, flushes = 0, flushFailures = 0, verifyFailures = 0, bufferedBytes = 0, droppedRecords = 0;
  uint32_t lastFlushAgeSec = 0, mountedHz = 0;
  char path[24] = "";
};

namespace detail {
inline SemaphoreHandle_t mutex = nullptr;
inline char buf[BUF_BYTES];
inline char cardTail[CARD_TAIL_BYTES];
inline size_t used = 0;
inline size_t tailUsed = 0;
inline bool atLineStart = true;
inline uint32_t fileCounter = 0;
inline Status st;
inline uint32_t lastFlushMs = 0;
inline void (*sink)(const char *level, const char *message) = nullptr;

struct Lock {
  Lock() { if (mutex) xSemaphoreTake(mutex, portMAX_DELAY); }
  ~Lock() { if (mutex) xSemaphoreGive(mutex); }
};

inline void report(const char *level, const char *message) {
  Serial.printf("@SD,%s,%s\n", level, message);
  if (sink) sink(level, message);
}

inline void append(const char *line, size_t len) {
  Lock lock;
  if (st.state == State::Disabled) return;
  if (used + len > BUF_BYTES) { ++st.droppedRecords; return; }
  memcpy(buf + used, line, len);
  used += len;
}

inline void isoUtc(int64_t ms, char *out, size_t size) {
  if (!ms) { *out = 0; return; }
  time_t seconds = ms / 1000; tm value{}; gmtime_r(&seconds, &value);
  strftime(out, size, "%Y-%m-%dT%H:%M:%SZ", &value);
}

inline void number(char *out, size_t size, float v, int decimals) {
  if (isfinite(v)) snprintf(out, size, "%.*f", decimals, v);
  else *out = 0;
}

inline void quoted(char *out, size_t size, const char *a, const char *b = nullptr) {
  size_t n = 0;
  if (size < 3) { *out = 0; return; }
  out[n++] = '"';
  for (const char *p : {a, b}) {
    if (!p) continue;
    if (p == b && n + 2 < size - 1) { out[n++] = ':'; out[n++] = ' '; }
    for (; *p && n < size - 2; ++p) out[n++] = (*p == '"' ? '\'' : (*p == '\n' || *p == '\r') ? ' ' : *p);
  }
  out[n++] = '"'; out[n] = 0;
}

inline void appendToVirtualCardLocked(const char *data, size_t n) {
  if (n >= CARD_TAIL_BYTES) {
    memcpy(cardTail, data + (n - CARD_TAIL_BYTES), CARD_TAIL_BYTES);
    tailUsed = CARD_TAIL_BYTES;
    return;
  }
  if (tailUsed + n > CARD_TAIL_BYTES) {
    const size_t drop = (tailUsed + n) - CARD_TAIL_BYTES;
    memmove(cardTail, cardTail + drop, tailUsed - drop);
    tailUsed -= drop;
  }
  memcpy(cardTail + tailUsed, data, n);
  tailUsed += n;
}

inline void startNewFileLocked() {
  ++fileCounter;
  snprintf(st.path, sizeof(st.path), "%s/b%05lu.csv", DIR, static_cast<unsigned long>(fileCounter));
  st.fileBytes = 0;
  tailUsed = 0;
  if (!atLineStart) {
    char *nl = static_cast<char *>(memchr(buf, '\n', used));
    const size_t cut = nl ? static_cast<size_t>(nl - buf) + 1 : used;
    memmove(buf, buf + cut, used - cut);
    used -= cut;
    atLineStart = true;
  }
  constexpr size_t H = sizeof(HEADER) - 1;
  if (used + H <= BUF_BYTES) {
    memmove(buf + H, buf, used);
    memcpy(buf, HEADER, H);
    used += H;
  }
}

inline bool mountVirtual(bool announce) {
  char pathCopy[24];
  {
    Lock lock;
    st.state = State::Ok;
    st.mountedHz = VIRTUAL_SPI_HZ;
    startNewFileLocked();
    lastFlushMs = millis();
    memcpy(pathCopy, st.path, sizeof(pathCopy));
  }
  if (announce) {
    char text[112];
    snprintf(text, sizeof(text), "Simulated SD backup mounted at 4000 kHz, virtual card, writing %s", pathCopy);
    report("info", text);
  }
  return true;
}

inline bool flush(bool partial) {
  Lock lock;
  if (st.state != State::Ok) return false;
  const size_t n = partial ? used : used - (used % SECTOR);
  lastFlushMs = millis();
  if (!n) return true;
  appendToVirtualCardLocked(buf, n);
  atLineStart = buf[n - 1] == '\n';
  memmove(buf, buf + n, used - n);
  used -= n;
  st.fileBytes += n;
  ++st.flushes;
  return true;
}
} // namespace detail

// ---------- public API (matches production sd_backup.h) ----------

inline bool flushAll() { return detail::flush(true); }

inline void setEventSink(void (*sink)(const char *, const char *)) { detail::sink = sink; }

inline void begin() {
  using namespace detail;
  if (!mutex) mutex = xSemaphoreCreateMutex();
  {
    Lock lock;
    used = 0;
    tailUsed = 0;
    atLineStart = true;
    st = Status{};
  }
  mountVirtual(true);
}

inline void reading(const dashboard::Sample &s) {
  using namespace detail;
  char utc[24], ratio[16], thr[16], t[16], rh[16], bt[16], hpa[16], status[176], line[320];
  isoUtc(s.sampledUtcMs, utc, sizeof(utc));
  number(ratio, sizeof(ratio), s.mqRatio, 4);
  number(thr, sizeof(thr), s.mqThresholdMv, 1);
  number(t, sizeof(t), s.ahtTemperatureC, 2);
  number(rh, sizeof(rh), s.humidityPct, 2);
  number(bt, sizeof(bt), s.bmpTemperatureC, 2);
  number(hpa, sizeof(hpa), s.pressureHpa, 2);
  quoted(status, sizeof(status), s.status);
  const int len = snprintf(line, sizeof(line), "R,%s,%llu,%lu,%u,%u,%s,%s,%s,%s,%s,%s,%lu,%s\n", utc,
                           static_cast<unsigned long long>(s.uptimeMs / 1000), static_cast<unsigned long>(s.seq),
                           s.mqRaw, s.mqMv, ratio, thr, t, rh, bt, hpa,
                           static_cast<unsigned long>(s.configRevision), status);
  if (len > 0 && static_cast<size_t>(len) < sizeof(line)) append(line, len);
}

inline void event(const char *level, const char *message, uint64_t uptimeMs, int64_t utcMs) {
  using namespace detail;
  char utc[24], text[224], line[300];
  isoUtc(utcMs, utc, sizeof(utc));
  quoted(text, sizeof(text), level, message);
  const int len = snprintf(line, sizeof(line), "E,%s,%llu,,,,,,,,,,,%s\n",
                           utc, static_cast<unsigned long long>(uptimeMs / 1000), text);
  if (len > 0 && static_cast<size_t>(len) < sizeof(line)) append(line, len);
}

inline void service() {
  using namespace detail;
  State state; size_t buffered; uint32_t lastMs;
  { Lock lock; state = st.state; buffered = used; lastMs = lastFlushMs; }
  const uint32_t now = millis();
  if (state == State::Ok) {
    if (buffered >= FLUSH_EARLY_BYTES || now - lastMs >= FLUSH_INTERVAL_MS) flush(false);
  }
}

inline Status status() {
  using namespace detail;
  Lock lock;
  Status s = st;
  s.bufferedBytes = used;
  s.lastFlushAgeSec = (millis() - lastFlushMs) / 1000;
  return s;
}

inline void statusText(char *out, size_t size, const char *sep) {
  const Status s = status();
  snprintf(out, size,
           "state=%s%sfile=%s%sfile_bytes=%lu%sbuffered=%lu%sflushes=%lu%sflush_failures=%lu%sverify_failures=%lu%sdropped=%lu%slast_flush_s=%lu%skhz=%lu%smode=simulated",
           stateName(s.state), sep, s.path[0] ? s.path : "-", sep, static_cast<unsigned long>(s.fileBytes), sep,
           static_cast<unsigned long>(s.bufferedBytes), sep, static_cast<unsigned long>(s.flushes), sep,
           static_cast<unsigned long>(s.flushFailures), sep, static_cast<unsigned long>(s.verifyFailures), sep,
           static_cast<unsigned long>(s.droppedRecords), sep, static_cast<unsigned long>(s.lastFlushAgeSec), sep,
           static_cast<unsigned long>(s.mountedHz / 1000), sep);
}

inline bool flushSectors() { return detail::flush(false); }

inline bool eject(const char *source) {
  using namespace detail;
  const bool ok = flush(true);
  { Lock lock; st.state = State::Disabled; st.mountedHz = 0; used = 0; atLineStart = true; }
  char text[112];
  snprintf(text, sizeof(text), "Simulated SD backup ejected by %s command; backup paused until SD MOUNT", source);
  report("info", text);
  return ok;
}

enum class MountResult : uint8_t { AlreadyMounted, Mounted, Failed };
inline MountResult remount() {
  using namespace detail;
  {
    Lock lock;
    if (st.state == State::Ok) return MountResult::AlreadyMounted;
    st.state = State::Absent;
  }
  return mountVirtual(true) ? MountResult::Mounted : MountResult::Failed;
}

inline bool tailLines(char *out, size_t size, char *path, size_t pathSize) {
  using namespace detail;
  if (!size) return false;
  *out = 0;
  Lock lock;
  if (st.state != State::Ok || !st.fileBytes || !tailUsed) return false;
  snprintf(path, pathSize, "%s", st.path);
  const size_t want = size - 1;
  const size_t start = tailUsed > want ? tailUsed - want : 0;
  const size_t n = tailUsed - start;
  memcpy(out, cardTail + start, n);
  out[n] = 0;
  char *first = out;
  if (start > 0 || st.fileBytes > tailUsed) {
    char *nl = strchr(out, '\n');
    first = nl ? nl + 1 : out + n;
  }
  char *last = strrchr(first, '\n');
  if (last) last[1] = 0; else *first = 0;
  if (first != out) memmove(out, first, strlen(first) + 1);
  return true;
}

// ---------- Demo-only state injection helpers ----------

inline void demoInjectError(bool verifyMismatch) {
  using namespace detail;
  {
    Lock lock;
    ++st.flushFailures;
    if (verifyMismatch) ++st.verifyFailures;
    st.state = State::Error;
    st.mountedHz = 0;
  }
  report("error", verifyMismatch
      ? "Demo trigger: simulated SD read-back verification mismatch; unmounted"
      : "Demo trigger: simulated SD write failure; unmounted, readings stay in RAM");
}

inline void demoInjectAbsent() {
  using namespace detail;
  {
    Lock lock;
    st.state = State::Absent;
    st.mountedHz = 0;
  }
  report("warn", "Demo trigger: simulated SD card absent");
}

inline void demoRecover() {
  using namespace detail;
  {
    Lock lock;
    st.flushFailures = 0;
    st.verifyFailures = 0;
  }
  if (status().state != State::Ok) mountVirtual(true);
  else report("info", "Demo trigger: simulated SD card healthy");
}

// Serial commands: SD STATUS, SD TAIL, SD FLUSH, SD EJECT, SD MOUNT.
inline bool command(const char *text) {
  using namespace detail;
  if (strncmp(text, "SD ", 3) != 0) return false;
  if (!strcmp(text, "SD STATUS")) {
    char line[280];
    statusText(line, sizeof(line), ",");
    Serial.printf("@SD,STATUS,%s\n", line);
  } else if (!strcmp(text, "SD TAIL")) {
    char tail[1024], path[24];
    if (!tailLines(tail, sizeof(tail), path, sizeof(path))) {
      Serial.println("@SD,TAIL,nothing_written_yet_this_boot (wait for a flush or send SD FLUSH)");
      return true;
    }
    Serial.printf("@SD,TAIL,%s,newest complete lines:\n%s@SD,TAIL,END\n", path, tail[0] ? tail : "(no complete line yet)\n");
  } else if (!strcmp(text, "SD FLUSH")) {
    Serial.println(flushSectors() ? "@SD,FLUSHED_WHOLE_SECTORS" : "@SD,ERROR,NOT_MOUNTED_OR_FAILED");
  } else if (!strcmp(text, "SD EJECT")) {
    Serial.println(eject("USB") ? "@SD,EJECTED_SAFE_TO_REMOVE,send SD MOUNT to resume" : "@SD,EJECTED_WITHOUT_FINAL_WRITE,send SD MOUNT to resume");
  } else if (!strcmp(text, "SD MOUNT")) {
    const MountResult m = remount();
    Serial.println(m == MountResult::AlreadyMounted ? "@SD,ALREADY_MOUNTED" : m == MountResult::Mounted ? "@SD,MOUNTED" : "@SD,ERROR,MOUNT_FAILED");
  } else Serial.println("@SD,ERROR,USE_SD_STATUS_TAIL_FLUSH_EJECT_MOUNT");
  return true;
}
} // namespace sdbackup
