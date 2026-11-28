#pragma once
#include <Arduino.h>
#include <lwip/tcp.h>
#include <lwip/tcpip.h>
#include "web_ui.h"

// Serial-only loopback check. lwIP receives on its own thread while the main
// loop serves the request. No second task or page-sized buffer is needed.
namespace ControllerCheck {
static tcp_pcb* active = nullptr;
struct Variant { const char* bytes; size_t size; const char* request; };
static Variant* expected = nullptr;
static const char status[] = "HTTP/1.1 200";
static size_t headerBytes, bodyBytes, delimiter;
static uint32_t lastData;
static bool headersDone, matches;

static err_t finish(tcp_pcb* pcb, bool completed) {
  const bool ok = completed && matches && headersDone && bodyBytes == expected->size;
  Serial.printf("[HTTPCheck] %s body=%u/%u\n", ok ? "PASS" : "FAIL",
                unsigned(bodyBytes), unsigned(expected->size));
  active = nullptr;
  tcp_recv(pcb, nullptr);
  tcp_err(pcb, nullptr);
  tcp_poll(pcb, nullptr, 0);
  if (completed && tcp_close(pcb) == ERR_OK) return ERR_OK;
  tcp_abort(pcb);
  return ERR_ABRT;
}

static err_t receive(void*, tcp_pcb* pcb, pbuf* packet, err_t) {
  if (!packet) return finish(pcb, true);
  lastData = millis();
  for (pbuf* part = packet; part; part = part->next) {
    const char* data = static_cast<const char*>(part->payload);
    size_t left = part->len;
    while (left && !headersDone) {
      const char c = *data++;
      --left;
      if (headerBytes < sizeof(status) - 1 && c != status[headerBytes]) matches = false;
      ++headerBytes;
      delimiter = c == "\r\n\r\n"[delimiter] ? delimiter + 1 : size_t(c == '\r');
      headersDone = delimiter == 4;
    }
    if (left) {
      if (bodyBytes + left > expected->size || memcmp(data, expected->bytes + bodyBytes, left))
        matches = false;
      bodyBytes += left;
    }
  }
  tcp_recved(pcb, packet->tot_len);
  pbuf_free(packet);
  return ERR_OK;
}

static void failed(void*, err_t error) {
  active = nullptr;
  Serial.printf("[HTTPCheck] FAIL socket=%d body=%u\n", int(error), unsigned(bodyBytes));
}

static err_t poll(void*, tcp_pcb* pcb) {
  if (millis() - lastData > 12000) return finish(pcb, false);
  return ERR_OK;
}

static err_t connected(void*, tcp_pcb* pcb, err_t) {
  if (tcp_write(pcb, expected->request, strlen(expected->request), 0) != ERR_OK) return finish(pcb, false);
  tcp_output(pcb);
  return ERR_OK;
}

static void begin(void* variant) {
  if (active) return;
  expected = static_cast<Variant*>(variant);
  active = tcp_new_ip_type(IPADDR_TYPE_V4);
  if (!active) { Serial.println("[HTTPCheck] FAIL socket allocation"); return; }
  headerBytes = bodyBytes = delimiter = 0;
  headersDone = false;
  matches = true;
  lastData = millis();
  tcp_recv(active, receive);
  tcp_err(active, failed);
  tcp_poll(active, poll, 2);
  ip_addr_t loopback;
  IP_ADDR4(&loopback, 127, 0, 0, 1);
  if (tcp_connect(active, &loopback, 80, connected) != ERR_OK) finish(active, false);
}

static void start(bool gzip) {
  static Variant identity = {MUSIC_UI, sizeof(MUSIC_UI) - 1,
    "GET /music HTTP/1.1\r\nHost: 127.0.0.1\r\nAccept-Encoding: gzip;q=0, identity\r\nConnection: close\r\n\r\n"};
  static Variant compressed = {MUSIC_UI_GZIP, sizeof(MUSIC_UI_GZIP) - 1,
    "GET /music HTTP/1.1\r\nHost: 127.0.0.1\r\nAccept-Encoding: gzip, deflate\r\nConnection: close\r\n\r\n"};
  if (tcpip_try_callback(begin, gzip ? &compressed : &identity) != ERR_OK) Serial.println("[HTTPCheck] FAIL queue");
}
}
