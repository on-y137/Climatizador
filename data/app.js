"use strict";

const byId = id => document.getElementById(id);
const decimal = new Intl.NumberFormat("es-PE", { minimumFractionDigits: 1, maximumFractionDigits: 1 });
const date = new Intl.DateTimeFormat("es-PE", {
  timeZone: "America/Lima", dateStyle: "short", timeStyle: "medium", hourCycle: "h23"
});
const number = value => Number.isFinite(value) ? decimal.format(value) : "—";
const units = { water: "°C", air: "°C", humidity: "% HR" };
const fields = Object.keys(units);
const inputFor = key => byId("set-" + key);
const calibrationUnits = { temp1: "°C", dht1: "pp", temp2: "°C", dht2: "pp", water: "°C" };
const calibrationFields = Object.keys(calibrationUnits);
const calibrationInput = key => byId("cal-" + key);
const calibrationSwitch = key => byId("use-" + key);
const calibrationBits = { dht1: 1, dht2: 2, temp1: 4, temp2: 8, water: 16 };
const enabledReadings = () => calibrationFields.reduce(
  (mask, key) => mask | (calibrationSwitch(key).checked ? calibrationBits[key] : 0), 0
);
const descriptions = {
  RECUPERACION: "Esperando lecturas estables",
  FALLO_RELE: "Falla en el control de una salida",
  FALLO_CONFIGURACION: "Calefacción suspendida por configuración inválida",
  FALLO_AGUA: "Calentador apagado por una falla del sensor en el agua",
  FALLO_INTERIOR: "Calefacción suspendida por falta de temperatura interior",
  AGUA_DESACTIVADA: "Calentador apagado por sensor del agua desactivado",
  DHT_EN_DESACUERDO: "Las temperaturas de los sensores interiores difieren demasiado",
  ALARMA_AGUA_CALIENTE: "Temperatura del agua por encima del límite de seguridad",
  ALARMA_INTERIOR_CALIENTE: "Temperatura interior por encima del límite de seguridad",
  TOPE_AGUA: "El agua llegó al límite configurado",
  MARGEN_TERMICO_AGOTADO: "Calefacción limitada por la temperatura interior",
  MARGEN_HUMEDAD_AGOTADO: "Calefacción limitada por la humedad interior",
  REPOSO_MINIMO: "Respetando el tiempo mínimo de apagado",
  CALENTANDO_AMBAS_CONSIGNAS: "Calentando por temperatura y humedad",
  CALENTANDO_INTERIOR: "Calentando por temperatura interior",
  CALENTANDO_POR_HUMEDAD: "Calentando para favorecer la evaporación",
  ENCENDIDO_MINIMO: "Completando el tiempo mínimo de encendido",
  DENTRO_DE_BANDA: "Temperatura y humedad cerca de los objetivos",
  VENTILANDO_CALOR: "Ventilando por temperatura interior alta",
  VENTILANDO_HUMEDAD: "Ventilando por exceso de humedad",
  CALENTANDO_Y_VENTILANDO: "Calentando por temperatura baja y ventilando por humedad alta",
  REPOSO_VENTILADOR: "Esperando el tiempo mínimo para volver a ventilar",
  ACTUALIZACION: "Control en pausa por actualización del firmware"
};
const sensorStates = {
  espera: "Esperando", ok: "Válido", error: "Error", sin_respuesta: "Sin respuesta",
  desactualizado: "Desactualizado", reintento: "Reintento · última válida", desactivado: "Desactivado"
};

// Mismo orden que los identificadores de aviso del firmware.
const noticeTexts = [
  descriptions.FALLO_RELE, descriptions.FALLO_CONFIGURACION, descriptions.FALLO_AGUA,
  descriptions.FALLO_INTERIOR, descriptions.ALARMA_AGUA_CALIENTE, descriptions.ALARMA_INTERIOR_CALIENTE,
  "El control solo cuenta con una lectura interior válida.",
  "Revisa la diferencia de temperatura entre los sensores interiores.",
  "Confirmando la diferencia de temperatura con nuevas lecturas.",
  value => "Hay " + number(value) + " puntos de diferencia de humedad entre los extremos. El control usa el promedio.",
  value => "Un sensor alcanzó " + number(value) + " % HR en su lectura corregida.",
  "Un objetivo está pendiente y el calentador alcanzó un límite.",
  "Un objetivo lleva 45 minutos sin alcanzarse. Revisa las condiciones de la cámara.",
  "Hora sin sincronizar. El historial usa tiempo de funcionamiento.",
  "El historial tiene una falla de almacenamiento.",
  "En este momento el equipo no puede guardar los ajustes.",
  "La pantalla del equipo aún no responde.",
  "Pausa por límite de encendido continuo"
];
const noticeText = (code, value) => {
  const template = noticeTexts[code];
  return typeof template === "function" ? template(value) : template;
};

let settings = null;
let calibration = null;
let calibrationRequest = false;
let status = null;
let writing = false;
let updating = false;
let settingsRequest = false;
let settingsRevision = 0;
let statusRequest = false;
let noticeHistoryRequest = false;
let shownNoticeHistory = "";

async function api(path, options = {}, timeoutMs = 8500) {
  const controller = new AbortController();
  const timeout = setTimeout(() => controller.abort(), timeoutMs);
  try {
    const response = await fetch(path, { ...options, signal: controller.signal, cache: "no-store" });
    const result = await response.json();
    if (!response.ok) throw new Error(result.message || "El equipo respondió con un error.");
    return result;
  } catch (error) {
    if (error.name === "AbortError" || error instanceof TypeError || error instanceof SyntaxError) {
      throw new Error("El equipo está sin conexión. Revisa la red Wi-Fi.");
    }
    throw error;
  } finally {
    clearTimeout(timeout);
  }
}

function pill(id, label, kind) {
  const element = byId(id);
  if (element.textContent !== label) element.textContent = label;
  element.className = "pill " + kind;
}

function message(id, label, kind = "") {
  const element = byId(id);
  element.textContent = label;
  element.className = "message " + kind;
}

function duration(seconds) {
  const parts = [
    [Math.floor(seconds / 86400), "d"],
    [Math.floor(seconds / 3600) % 24, "h"],
    [Math.floor(seconds / 60) % 60, "min"]
  ].filter(([value]) => value);
  return parts.length ? parts.map(([value, unit]) => value + " " + unit).join(" ") : Math.floor(seconds) + " s";
}

function renderStatus(s) {
  pill("connection", "En línea", "good");
  for (const key of fields) byId(key).textContent = number(s[key]);
  pill("relay", s.relay ? "Calentador encendido" : "Calentador apagado", s.relay ? "attention" : "neutral");
  pill("fan", s.fan ? "Ventilador encendido" : "Ventilador apagado", s.fan ? "good" : "neutral");
  byId("mode").textContent = descriptions[s.mode] || s.mode;
  byId("uptime").textContent = duration(s.uptime);
  byId("clock").textContent = s.clock ? date.format(s.clock * 1000) : "Sin sincronizar";
  byId("measurement").textContent = s.lastMeasurement ? "Último muestreo · " + date.format(s.lastMeasurement * 1000) :
    s.measurementAge !== null ? "Último muestreo · hace " + duration(s.measurementAge) : "Esperando la primera medición";
  byId("firmware").textContent = "ESP32 · v" + s.firmware;

  const rows = byId("sensor-rows").rows;
  const sensors = [...s.dht, { ...s.probe, temperature: s.water, humidity: null }];
  sensors.forEach((sensor, index) => {
    const cells = rows[index].cells;
    cells[1].textContent = number(sensor.temperature);
    cells[2].textContent = number(sensor.humidity);
    cells[3].textContent = sensorStates[sensor.state] || "Error";
    cells[4].textContent = sensor.errors;
    if (sensor.age !== null) cells[3].title = "Última lectura válida hace " + duration(sensor.age);
    else cells[3].removeAttribute("title");
  });
  const originals = {
    temp1: s.dht[0].originalTemperature, dht1: s.dht[0].originalHumidity,
    temp2: s.dht[1].originalTemperature, dht2: s.dht[1].originalHumidity,
    water: s.probe.originalTemperature
  };
  for (const key of calibrationFields) {
    const unit = calibrationUnits[key] === "pp" ? "% HR" : "°C";
    byId("raw-" + key).textContent = Number.isFinite(originals[key])
      ? number(originals[key]) + " " + unit : "—";
  }

  const lastProbe = byId("probe-last");
  lastProbe.hidden = s.probe.state === "ok" || s.probe.lastValid === null;
  if (!lastProbe.hidden) {
    lastProbe.textContent = "Última lectura válida del agua · " + number(s.probe.lastValid) +
      " °C hace " + duration(s.probe.age);
  }

  const values = { 9: s.humidityDifference, 10: s.highestHumidity };
  const warnings = noticeTexts.flatMap((_, code) => {
    if (!(s.notices & (1 << code))) return [];
    return [noticeText(code, values[code])];
  });
  const list = byId("warnings");
  const text = warnings.join("\n");
  if (list.dataset.content !== text) {
    list.dataset.content = text;
    list.replaceChildren(...warnings.map(value => {
      const item = document.createElement("li");
      item.textContent = value;
      return item;
    }));
  }
  list.hidden = warnings.length === 0;
}

async function refreshNoticeHistory() {
  if (noticeHistoryRequest || updating || !byId("notice-history").open) return;
  noticeHistoryRequest = true;
  try {
    const entries = await api("/api/notices");
    const serialized = JSON.stringify(entries);
    const list = byId("notice-history-list");
    if (serialized !== shownNoticeHistory) {
      shownNoticeHistory = serialized;
      list.replaceChildren(...entries.map(([code, epoch, value10]) => {
        const item = document.createElement("li");
        item.textContent = noticeText(code, value10 / 10);
        if (epoch) {
          const stamp = document.createElement("time");
          stamp.className = "muted";
          stamp.dateTime = new Date(epoch * 1000).toISOString();
          stamp.textContent = date.format(epoch * 1000);
          item.append(stamp);
        }
        return item;
      }));
    }
    list.hidden = entries.length === 0;
    message("notice-history-message", entries.length ? "" : "Todavía no hay avisos registrados.");
  } catch (error) {
    message("notice-history-message", error.message, "error");
  } finally {
    noticeHistoryRequest = false;
  }
}

byId("notice-history").addEventListener("toggle", refreshNoticeHistory);

async function refreshStatus() {
  if (statusRequest || updating) return;
  statusRequest = true;
  try {
    status = await api("/api/status");
    renderStatus(status);
    refreshNoticeHistory();
  } catch {
    status = null;
    pill("connection", "Sin conexión", "problem");
    pill("relay", "Calentador —", "neutral");
    pill("fan", "Ventilador —", "neutral");
    for (const key of [...fields, "uptime", "clock"]) byId(key).textContent = "—";
    for (const row of byId("sensor-rows").rows) {
      for (const cell of Array.from(row.cells).slice(1)) {
        cell.textContent = "—";
        cell.removeAttribute("title");
      }
    }
    byId("probe-last").hidden = true;
    for (const key of calibrationFields) byId("raw-" + key).textContent = "—";
    byId("mode").textContent = "Estado del control no disponible";
    byId("measurement").textContent = "Mediciones no disponibles";
    byId("warnings").hidden = true;
  } finally {
    statusRequest = false;
    showPending();
    updateDownload();
    if (status && !calibration && byId("sensor-calibration").open) refreshCalibration();
  }
}

function editsPending() {
  return settings && fields.some(key => inputFor(key).valueAsNumber !== settings[key]);
}

function calibrationEditsPending() {
  return calibration && (enabledReadings() !== calibration.enabled ||
    calibrationFields.some(key => calibrationInput(key).valueAsNumber !== calibration[key]));
}

function showPending() {
  const pending = editsPending();
  pill("pending", settings ? (pending ? "Cambios pendientes" : "Configuración actual") : "Ajustes no disponibles",
    pending ? "attention" : "neutral");
  const online = status && !writing && !updating;
  byId("save").disabled = !online || !status.nvs || !pending;
  byId("sync").disabled = !online;
  byId("admin-key").disabled = !online;
  byId("firmware-send").disabled = !online;
  byId("firmware-file").disabled = updating;
  byId("firmware-key").disabled = updating;
  for (const key of fields) inputFor(key).disabled = !settings || writing || updating;
  const calibrationReady = online && status.nvs && calibration && !calibrationRequest;
  byId("calibration-key").disabled = !calibrationReady;
  byId("calibration-save").disabled = !calibrationReady || !calibrationEditsPending();
  for (const key of calibrationFields) {
    calibrationInput(key).disabled = !calibrationReady;
    calibrationSwitch(key).disabled = !calibrationReady;
  }
}

function showSettings(next, replaceDraft) {
  settings = next;
  for (const key of fields) {
    const input = inputFor(key);
    input.min = next[key + "Min"];
    input.max = next[key + "Max"];
    if (replaceDraft) input.value = next[key].toFixed(1);
    byId("active-" + key).textContent = "Configuración actual " + number(next[key]) + " " + units[key];
  }
  showPending();
}

async function refreshSettings() {
  if (settingsRequest || writing || updating) return;
  settingsRequest = true;
  // Una respuesta anterior a un guardado no debe reemplazar la configuración recién aplicada.
  const revision = settingsRevision;
  try {
    const next = await api("/api/settings");
    if (revision === settingsRevision) showSettings(next, !editsPending());
  } catch (error) {
    if (!settings) message("config-message", error.message, "error");
  } finally {
    settingsRequest = false;
  }
}

async function writeSettings(clock) {
  if (writing || updating || !status) return;
  const keyInput = byId("admin-key");
  if (!keyInput.reportValidity()) return;
  const body = clock ? { epoch: Math.floor(Date.now() / 1000) } :
    Object.fromEntries(fields.map(key => [key, inputFor(key).valueAsNumber]));
  const adminKey = keyInput.value;
  keyInput.value = "";
  writing = true;
  ++settingsRevision;
  showPending();
  message("config-message", clock ? "Sincronizando hora…" : "Guardando ajustes…");
  try {
    const result = await api(clock ? "/api/clock" : "/api/settings", {
      method: "POST", headers: { "Content-Type": "application/json", "X-Admin-Key": adminKey },
      body: JSON.stringify(body)
    });
    if (clock) {
      message("config-message", "Hora sincronizada con este dispositivo.", "success");
      refreshStatus();
    } else {
      showSettings(result, true);
      message("config-message", result.changed ? "Ajustes guardados." : "Coincide con la configuración actual.", "success");
    }
  } catch (error) {
    message("config-message", error.message, "error");
  } finally {
    writing = false;
    showPending();
  }
}

byId("settings-form").addEventListener("submit", event => {
  event.preventDefault();
  writeSettings(false);
});
byId("sync").addEventListener("click", () => writeSettings(true));
for (const key of fields) inputFor(key).addEventListener("input", showPending);

function showCalibration(next, replaceDraft) {
  calibration = { ...next, enabled: next.enabled ?? 31 };
  for (const key of calibrationFields) {
    const input = calibrationInput(key);
    const humidity = calibrationUnits[key] === "pp";
    input.min = humidity ? next.min : next.tempMin;
    input.max = humidity ? next.max : next.tempMax;
    if (replaceDraft) {
      input.value = next[key].toFixed(1);
      calibrationSwitch(key).checked = Boolean(calibration.enabled & calibrationBits[key]);
    }
    const sign = next[key] > 0 ? "+" : "";
    byId("saved-" + key).textContent = "Guardada " + sign + number(next[key]) + " " + calibrationUnits[key];
  }
}

async function refreshCalibration() {
  if (calibrationRequest || writing || updating) return;
  calibrationRequest = true;
  showPending();
  try {
    const next = await api("/api/calibration");
    showCalibration(next, !calibrationEditsPending());
    message("calibration-message", "");
  } catch (error) {
    message("calibration-message", error.message, "error");
  } finally {
    calibrationRequest = false;
    showPending();
  }
}

byId("sensor-calibration").addEventListener("toggle", event => {
  if (event.target.open) refreshCalibration();
});
for (const key of calibrationFields) {
  calibrationInput(key).addEventListener("input", showPending);
  calibrationSwitch(key).addEventListener("change", showPending);
}

byId("calibration-form").addEventListener("submit", async event => {
  event.preventDefault();
  if (byId("calibration-save").disabled) return;
  const body = Object.fromEntries(calibrationFields.map(key => [key, calibrationInput(key).valueAsNumber]));
  body.enabled = enabledReadings();
  const keyInput = byId("calibration-key");
  const password = keyInput.value;
  keyInput.value = "";
  writing = true;
  showPending();
  message("calibration-message", "Guardando calibración…");
  try {
    const next = await api("/api/calibration", {
      method: "POST", headers: { "Content-Type": "application/json", "X-Admin-Key": password },
      body: JSON.stringify(body)
    });
    showCalibration(next, true);
    message("calibration-message", next.changed ? "Calibración guardada." : "La calibración ya estaba guardada.", "success");
    refreshStatus();
  } catch (error) {
    message("calibration-message", error.message, "error");
  } finally {
    writing = false;
    showPending();
  }
});

byId("firmware-form").addEventListener("submit", async event => {
  event.preventDefault();
  if (writing || updating || !status) return;
  const file = byId("firmware-file").files[0];
  if (!file || !file.name.toLowerCase().endsWith(".bin")) {
    message("firmware-message", "Selecciona el archivo firmware.bin.", "error");
    return;
  }
  const keyInput = byId("firmware-key");
  const key = keyInput.value;
  keyInput.value = "";
  updating = true;
  showPending();
  updateDownload();
  message("firmware-message", "Enviando y verificando el firmware. Mantén esta página abierta…");
  try {
    await api("/api/firmware", {
      method: "POST", headers: { "Content-Type": "application/octet-stream", "X-Admin-Key": key },
      body: file
    }, 100000);
    byId("firmware-file").value = "";
    status = null;
    message("firmware-message", "Firmware recibido. Cuando vuelva la red Wi-Fi del equipo, recarga esta página para comprobar la versión.", "success");
  } catch (error) {
    message("firmware-message", error.message, "error");
  } finally {
    updating = false;
    showPending();
    updateDownload();
  }
});

let history = { now: 0, samples: [] };
let historyRevision = 0;
let selected = -1;
let hours = 1;
// Las columnas corresponden al orden de lecturas que devuelve /api/history.
const series = [
  { key: "air", column: 2, color: "#12684f", min: 18, max: 32 },
  { key: "water", column: 3, color: "#235d91", min: 20, max: 33 },
  { key: "humidity", column: 4, color: "#755187", min: 50, max: 95 }
];
const BootFlag = 16;
const RelayFlag = 8;
const FanOnFlag = 64;
const FanRecordedFlag = 128;
const chartMargins = { left: 39, right: 15, top: 14, bottom: 26 };

function renderChart(config) {
  const canvas = byId("chart-" + config.key);
  const width = canvas.clientWidth;
  const height = canvas.clientHeight;
  const scale = Math.min(window.devicePixelRatio || 1, 2);
  if (!width || !height) return;
  canvas.width = Math.round(width * scale);
  canvas.height = Math.round(height * scale);
  const ctx = canvas.getContext("2d");
  if (!ctx) return;
  ctx.scale(scale, scale);
  const { left, right, top, bottom } = chartMargins;
  const plotWidth = width - left - right;
  const plotHeight = height - top - bottom;
  const extent = hours * 3600;
  const x = time => left + (1 - (history.now - time) / extent) * plotWidth;
  const values = history.samples.map(sample => sample[config.column]).filter(Number.isFinite);
  let min = config.min;
  let max = config.max;
  if (values.length) {
    min = Math.floor(Math.min(...values));
    max = Math.max(min + (config.column === 4 ? 4 : 2), Math.ceil(Math.max(...values)));
  }
  if (byId("chart-scale").value === "zero") {
    min = Math.min(0, min);
    max = Math.max(0, max);
  }
  const y = value => top + (1 - (value - min) / (max - min)) * plotHeight;

  ctx.font = "13px system-ui, sans-serif";
  ctx.fillStyle = "#536b65";
  ctx.strokeStyle = "#d9e5df";
  ctx.lineWidth = 1;
  for (let i = 0; i <= 4; i++) {
    const height = top + i * plotHeight / 4;
    ctx.beginPath();
    ctx.moveTo(left, height);
    ctx.lineTo(width - right, height);
    ctx.stroke();
    ctx.textAlign = "right";
    ctx.fillText(number(max - i * (max - min) / 4), left - 5, height + 4);
  }
  ctx.beginPath();
  ctx.moveTo(left, top);
  ctx.lineTo(left, height - bottom);
  ctx.stroke();
  for (const [fraction, alignment] of [[0, "left"], [0.5, "center"], [1, "right"]]) {
    const remaining = hours * (1 - fraction);
    const label = remaining === 0 ? "Ahora" : hours === 1 ? "−" + remaining * 60 + " min" : "−" + remaining + " h";
    ctx.textAlign = alignment;
    ctx.fillText(label, left + fraction * plotWidth, height - 6);
  }

  ctx.strokeStyle = config.color;
  ctx.fillStyle = config.color;
  ctx.lineWidth = 2;
  ctx.beginPath();
  let previous = null;
  for (const sample of history.samples) {
    const value = sample[config.column];
    if (Number.isFinite(value)) {
      if (!previous || (sample[5] & BootFlag) || sample[0] - previous[0] > 450) {
        ctx.moveTo(x(sample[0]), y(value));
      } else {
        ctx.lineTo(x(sample[0]), y(value));
      }
      previous = sample;
    } else {
      previous = null;
    }
  }
  ctx.stroke();
  if (values.length <= 72) {
    for (const sample of history.samples) {
      const value = sample[config.column];
      if (!Number.isFinite(value)) continue;
      ctx.beginPath();
      ctx.arc(x(sample[0]), y(value), 2, 0, 2 * Math.PI);
      ctx.fill();
    }
  }
  const active = history.samples[selected];
  if (active) {
    ctx.strokeStyle = "#82978e";
    ctx.lineWidth = 1;
    ctx.beginPath();
    ctx.moveTo(x(active[0]), top);
    ctx.lineTo(x(active[0]), height - bottom);
    ctx.stroke();
    const value = active[config.column];
    if (Number.isFinite(value)) {
      const px = x(active[0]);
      const py = y(value);
      ctx.beginPath();
      ctx.arc(px, py, 4, 0, 2 * Math.PI);
      ctx.fill();

      const label = number(value) + " " + units[config.key];
      ctx.font = "600 13px system-ui, sans-serif";
      const labelWidth = Math.ceil(ctx.measureText(label).width) + 12;
      const labelX = Math.max(4, Math.min(px + 8, width - labelWidth - 4));
      const labelY = Math.max(2, py - 27);
      ctx.fillRect(labelX, labelY, labelWidth, 21);
      ctx.textAlign = "left";
      ctx.fillStyle = "#fff";
      ctx.fillText(label, labelX + 6, labelY + 15);
    }
  }
}

function renderHistory() {
  series.forEach(renderChart);
  const active = history.samples[selected];
  const point = byId("point");
  if (!active) {
    point.textContent = "Sin muestra seleccionada";
    return;
  }
  const [time, epoch, air, water, humidity, flags] = active;
  const label = epoch ? date.format(epoch * 1000) : "Sin fecha sincronizada";
  point.textContent = label + " · hace " + duration(history.now - time) + " de funcionamiento · Interior " +
    number(air) + " °C · Agua " + number(water) + " °C · Humedad " + number(humidity) +
    " % HR · Calentador " + (flags & RelayFlag ? "encendido" : "apagado") +
    (flags & FanRecordedFlag ? " · Ventilador " + (flags & FanOnFlag ? "encendido" : "apagado") : "");
}

async function refreshHistory() {
  if (updating) return;
  const revision = ++historyRevision;
  try {
    const next = await api("/api/history?hours=" + hours);
    if (revision !== historyRevision) return;
    const selectedTime = history.samples[selected]?.[0];
    history = next;
    selected = next.samples.findIndex(sample => sample[0] === selectedTime);
    const text = !next.complete ? "Hay segmentos que no se pudieron leer." : next.samples.length ?
      next.samples.length + (next.samples.length === 1 ? " muestra" : " muestras") :
      "Todavía no hay muestras en este periodo.";
    message("history-message", text, next.complete ? "" : "error");
    renderHistory();
  } catch (error) {
    if (revision === historyRevision) message("history-message", error.message, "error");
  }
}

let downloadingHistory = false;
function updateDownload() {
  const max = status?.csvMaxHours;
  byId("download-history").disabled = updating || downloadingHistory || !status?.filesystem || !max || hours > max;
  byId("download-help").textContent = max && hours > max
    ? "Selecciona hasta " + max + " horas para descargar el CSV."
    : "El CSV incluye el periodo seleccionado.";
}

byId("download-history").addEventListener("click", async () => {
  const period = hours;
  const controller = new AbortController();
  const timeout = setTimeout(() => controller.abort(), 9500);
  downloadingHistory = true;
  updateDownload();
  message("download-message", "Preparando el archivo…");
  try {
    const response = await fetch("/api/history.csv?hours=" + period, {
      signal: controller.signal, cache: "no-store"
    });
    if (!response.ok) {
      const detail = await response.json();
      throw new Error(detail.message);
    }
    const url = URL.createObjectURL(await response.blob());
    const link = document.createElement("a");
    link.href = url;
    link.download = "historial-climatizador-" + period + "h.csv";
    document.body.append(link);
    link.click();
    link.remove();
    setTimeout(() => URL.revokeObjectURL(url), 1000);
    message("download-message", "Archivo CSV descargado.", "success");
  } catch (error) {
    const interrupted = error.name === "AbortError" || error instanceof TypeError;
    message("download-message", interrupted ? "La descarga se interrumpió. Intenta con un periodo más corto."
      : error.message, "error");
  } finally {
    clearTimeout(timeout);
    downloadingHistory = false;
    updateDownload();
  }
});

for (const config of series) {
  const canvas = byId("chart-" + config.key);
  canvas.addEventListener("pointerdown", event => {
    const bounds = canvas.getBoundingClientRect();
    const fraction = (event.clientX - bounds.left - chartMargins.left) /
      (bounds.width - chartMargins.left - chartMargins.right);
    const position = history.now - (1 - fraction) * hours * 3600;
    let best = Infinity;
    for (const [index, sample] of history.samples.entries()) {
      const distance = Math.abs(sample[0] - position);
      if (distance < best) {
        selected = index;
        best = distance;
      }
    }
    renderHistory();
  });
  canvas.addEventListener("keydown", event => {
    if (!["ArrowLeft", "ArrowRight", "Home", "End"].includes(event.key) || !history.samples.length) return;
    event.preventDefault();
    const last = history.samples.length - 1;
    if (event.key === "Home") selected = 0;
    else if (event.key === "End") selected = last;
    else if (selected === -1) selected = last;
    else selected = Math.max(0, Math.min(last, selected + (event.key === "ArrowRight" ? 1 : -1)));
    renderHistory();
  });
}
byId("chart-scale").addEventListener("change", renderHistory);
byId("period").addEventListener("change", event => {
  hours = Number(event.target.value);
  updateDownload();
  history = { now: 0, samples: [] };
  selected = -1;
  renderHistory();
  message("history-message", "Cargando historial…");
  refreshHistory();
});
const observer = new ResizeObserver(renderHistory);
observer.observe(byId("history"));

refreshStatus();
refreshSettings();
refreshHistory();
setInterval(refreshStatus, 3000);
setInterval(refreshSettings, 15000);
setInterval(refreshHistory, 60000);
