#include "monitor_wifi.h"
#include "logging.h"
#include "config.h"
#include <WiFi.h>
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <lwip/sockets.h>

namespace {
WiFiServer servidor(IPAddress(Config::IpPuntoAcceso), Config::PuertoMonitorWifi, 1);
WiFiClient cliente;
uint64_t siguienteIntento = 0;
uint32_t enviado = 0;

portMUX_TYPE bloqueo = portMUX_INITIALIZER_UNLOCKED;
char registros[4096];
uint32_t escritos = 0;
size_t disponibles = 0;

bool sinDatos() { return errno == EWOULDBLOCK || errno == EAGAIN; }
}

void guardarMensajeMonitorWifi(const char* linea, size_t longitud) {
    // Quien registra un mensaje solo copia memoria y no depende del cliente Wi-Fi.
    portENTER_CRITICAL(&bloqueo);
    const size_t inicio = escritos % sizeof(registros);
    const size_t primeraParte = std::min(longitud, sizeof(registros) - inicio);
    memcpy(registros + inicio, linea, primeraParte);
    memcpy(registros, linea + primeraParte, longitud - primeraParte);
    escritos += longitud;
    disponibles = std::min(disponibles + longitud, sizeof(registros));
    portEXIT_CRITICAL(&bloqueo);
}

void atenderMonitorWifi(uint64_t ahora, bool redActiva) {
    if (!redActiva) {
        cliente.stop();
        if (servidor) servidor.end();
        siguienteIntento = 0;
        return;
    }
    if (!servidor) {
        if (ahora < siguienteIntento) return;
        siguienteIntento = ahora + Config::NetworkRetryMs;
        servidor.begin();
        if (!servidor) {
            servidor.end();
            logMessage(Level::Warn, "MONITOR", "No se pudo abrir el puerto TCP %u.", unsigned(Config::PuertoMonitorWifi));
            return;
        }
        logMessage(Level::Info, "MONITOR", "Registros por Wi-Fi en socket://%s:%u (solo lectura).",
                   WiFi.softAPIP().toString().c_str(), unsigned(Config::PuertoMonitorWifi));
    }
    if (cliente.fd() < 0) {
        cliente = servidor.accept();
        if (cliente.fd() < 0) return;
        portENTER_CRITICAL(&bloqueo);
        enviado = escritos - disponibles;
        portEXIT_CRITICAL(&bloqueo);
    } else if (servidor.hasClient()) {
        servidor.accept().stop();
    }

    char salida[512];
    const int fd = cliente.fd();
    const auto entrada = recv(fd, salida, sizeof(salida), MSG_DONTWAIT);
    if (entrada == 0 || (entrada < 0 && !sinDatos())) {
        cliente.stop();
        return;
    }

    portENTER_CRITICAL(&bloqueo);
    if (escritos - enviado > disponibles) enviado = escritos - disponibles;
    const size_t inicio = enviado % sizeof(registros);
    const size_t longitud = std::min({size_t(escritos - enviado), sizeof(salida), sizeof(registros) - inicio});
    memcpy(salida, registros + inicio, longitud);
    portEXIT_CRITICAL(&bloqueo);
    if (!longitud) return;
    const auto bytes = send(fd, salida, longitud, MSG_DONTWAIT);
    if (bytes > 0) enviado += bytes;
    else if (bytes < 0 && !sinDatos()) cliente.stop();
}
