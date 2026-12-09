/**
 * Dashboard data endpoint for an ESP32 e-paper display.
 * Returns one small JSON: weather (yr.no / MET Norway), calendar, quote of the day.
 *
 * Deploy: Deploy > New deployment > Web app
 *   Execute as: Me    Who has access: Anyone
 * Call it with:  <web app url>?key=YOUR_SECRET
 */

const CONFIG = {
  SECRET: 'change-me-to-a-long-random-string',
  LAT: 59.2827,   // Kopervik (approximate, adjust if you like)
  LON: 5.3055,
  TZ: 'Europe/Oslo',
  // MET Norway requires an identifying User-Agent with contact info
  USER_AGENT: 'esp32-dashboard/1.0 your-email@example.com',
  FORECAST_DAYS: 5,
  MAX_EVENTS: 10,
};

// Replace with quotes you like. One is picked per day.
const QUOTES = [
  ['There is no bad weather, only bad clothes.', 'Norwegian saying'],
  ['We suffer more often in imagination than in reality.', 'Seneca'],
  ['Well begun is half done.', 'Aristotle'],
  ['The journey of a thousand miles begins with a single step.', 'Lao Tzu'],
  ['Do what you can, with what you have, where you are.', 'Theodore Roosevelt'],
];

function doGet(e) {
  if (!e || !e.parameter || e.parameter.key !== CONFIG.SECRET) {
    return json_({ error: 'unauthorized' });
  }
  const now = new Date();
  return json_({
    updated: Utilities.formatDate(now, CONFIG.TZ, 'HH:mm'),
    date: Utilities.formatDate(now, CONFIG.TZ, 'EEE d MMM'),
    weather: safe_(getWeather_),
    events: safe_(function () { return getEvents_(now); }),
    quote: getQuote_(now),
  });
}

function safe_(fn) {
  try {
    return fn();
  } catch (err) {
    return { error: String(err) };
  }
}

function json_(obj) {
  return ContentService.createTextOutput(JSON.stringify(obj))
    .setMimeType(ContentService.MimeType.JSON);
}

// ---------- Weather ----------

function getWeather_() {
  const cache = CacheService.getScriptCache();
  const cached = cache.get('weather');
  if (cached) return JSON.parse(cached);

  const url = 'https://api.met.no/weatherapi/locationforecast/2.0/compact' +
    '?lat=' + CONFIG.LAT + '&lon=' + CONFIG.LON;
  const res = UrlFetchApp.fetch(url, {
    headers: { 'User-Agent': CONFIG.USER_AGENT },
    muteHttpExceptions: true,
  });
  if (res.getResponseCode() !== 200) {
    return { error: 'met.no HTTP ' + res.getResponseCode() };
  }

  const series = JSON.parse(res.getContentText()).properties.timeseries;

  // Current conditions from the first entry
  const first = series[0].data;
  const nextHour = first.next_1_hours || first.next_6_hours || {};
  const now = {
    temp: Math.round(first.instant.details.air_temperature),
    wind: Math.round(first.instant.details.wind_speed),
    symbol: nextHour.summary ? nextHour.summary.symbol_code : null,
    precip: nextHour.details ? nextHour.details.precipitation_amount : 0,
  };

  // Group by local day: min/max temp, symbol closest to noon
  const order = [];
  const days = {};
  series.forEach(function (entry) {
    const d = new Date(entry.time);
    const key = Utilities.formatDate(d, CONFIG.TZ, 'yyyy-MM-dd');
    const hour = Number(Utilities.formatDate(d, CONFIG.TZ, 'H'));
    const temp = entry.data.instant.details.air_temperature;
    if (!days[key]) {
      days[key] = {
        day: Utilities.formatDate(d, CONFIG.TZ, 'EEE'),
        min: temp,
        max: temp,
        symbol: null,
        bestGap: 99,
      };
      order.push(key);
    }
    const day = days[key];
    day.min = Math.min(day.min, temp);
    day.max = Math.max(day.max, temp);
    const block = entry.data.next_6_hours;
    if (block && block.summary) {
      const gap = Math.abs(hour - 12);
      if (gap < day.bestGap) {
        day.bestGap = gap;
        day.symbol = block.summary.symbol_code;
      }
    }
  });

  const forecast = order.slice(0, CONFIG.FORECAST_DAYS).map(function (key) {
    const day = days[key];
    return {
      day: day.day,
      min: Math.round(day.min),
      max: Math.round(day.max),
      symbol: day.symbol,
    };
  });

  const result = { now: now, days: forecast };
  cache.put('weather', JSON.stringify(result), 1800); // 30 min
  return result;
}

// ---------- Calendar ----------

function getEvents_(now) {
  const start = new Date(now);
  start.setHours(0, 0, 0, 0);
  const end = new Date(start.getTime() + 2 * 24 * 3600 * 1000);
  const todayKey = Utilities.formatDate(now, CONFIG.TZ, 'yyyy-MM-dd');

  const events = CalendarApp.getDefaultCalendar().getEvents(start, end);
  return events.slice(0, CONFIG.MAX_EVENTS).map(function (ev) {
    const startKey = Utilities.formatDate(ev.getStartTime(), CONFIG.TZ, 'yyyy-MM-dd');
    const title = ev.getTitle();
    return {
      d: startKey > todayKey ? 1 : 0, // 0 = today, 1 = tomorrow
      t: ev.isAllDayEvent()
        ? 'all day'
        : Utilities.formatDate(ev.getStartTime(), CONFIG.TZ, 'HH:mm'),
      title: title.length > 40 ? title.substring(0, 39) + '…' : title,
    };
  });
}

// ---------- Quote ----------

function getQuote_(now) {
  const startOfYear = new Date(now.getFullYear(), 0, 0);
  const dayOfYear = Math.floor((now - startOfYear) / 86400000);
  const q = QUOTES[dayOfYear % QUOTES.length];
  return { text: q[0], author: q[1] };
}
