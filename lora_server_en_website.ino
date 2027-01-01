
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <WiFi.h>
#include <WebServer.h>
#include <HTTPClient.h>

// ==========================================
// WIFI
// ==========================================

const char* ssid = "";
const char* password = "";

WebServer server(80);

// ==========================================
// RASPBERRY PI DATABASE
// ==========================================

const char* databaseURL =
    "http://192.168.0.215:5000/api/metingen";

// ==========================================
// LORA
// ==========================================

#define LORA_RX 16
#define LORA_TX 17

HardwareSerial LoRa(2);

char ontvangenBericht[220];
int berichtIndex = 0;

// ==========================================
// TFT
// ==========================================

#define TFT_SCLK 18
#define TFT_MOSI 19
#define TFT_CS   13
#define TFT_DC   14
#define TFT_RST  23

Adafruit_ST7735 tft =
    Adafruit_ST7735(TFT_CS, TFT_DC, TFT_RST);

// ==========================================
// SENSORWAARDEN
// ==========================================

int bodemvocht = 0;
float licht = 0.0;
float temperatuur = 0.0;

int aantalBerichten = 0;

bool serreVerbonden = false;

unsigned long laatsteOntvangst = 0;
unsigned long laatsteWiFiControle = 0;

// ==========================================
// DATABASE STATUS
// ==========================================

bool databaseMetingWacht = false;

unsigned long laatsteDatabasePoging = 0;

const unsigned long databaseRetryInterval = 10000;

// ==========================================
// ACK EN COMMANDO STATUS
// ==========================================

String laatsteACK = "";
String laatsteCommandoFout = "";

String laatsteCommando = "";
String laatsteCommandoStatus = "Nog geen commando verstuurd";

bool commandoBezig = false;

// ==========================================
// FUNCTIEDECLARATIES
// ==========================================

String haalWaarde(String bericht, String sleutel);

void verwerkData(String bericht);
void verwerkLoRa();
void stuurMetingNaarDatabase();

// ==========================================
// METING NAAR RASPBERRY PI VERSTUREN
// ==========================================

void stuurMetingNaarDatabase() {

    // Alleen proberen als er een meting klaarstaat

    if (!databaseMetingWacht) {
        return;
    }

    // Maximaal één poging per 10 seconden

    if (laatsteDatabasePoging != 0 &&
        millis() - laatsteDatabasePoging < databaseRetryInterval) {
        return;
    }

    laatsteDatabasePoging = millis();

    // Controleren of WiFi verbonden is

    if (WiFi.status() != WL_CONNECTED) {

        Serial.println("DATABASE: WiFi niet verbonden.");

        return;
    }

    HTTPClient http;

    Serial.println("\n--- DATABASE VERBINDING ---");

    Serial.print("Verbinden met Raspberry Pi: ");
    Serial.println(databaseURL);

    if (!http.begin(databaseURL)) {

        Serial.println("FOUT: HTTP begin mislukt!");

        return;
    }

    http.setTimeout(2500);

    http.addHeader("Content-Type", "application/json");

    // JSON samenstellen

    String json = "{";

    json += "\"bodemvocht\":" + String(bodemvocht) + ",";
    json += "\"licht\":" + String(licht, 1) + ",";
    json += "\"temperatuur\":" + String(temperatuur, 1);

    json += "}";

    Serial.println("Verstuurde JSON:");
    Serial.println(json);

    int httpCode = http.POST(json);

    if (httpCode == 201) {

        Serial.println("DATABASE: Meting succesvol opgeslagen!");

        Serial.println(http.getString());

        databaseMetingWacht = false;

    }

    else {

        Serial.print("DATABASE FOUT. HTTP-code: ");
        Serial.println(httpCode);

        if (httpCode < 0) {

            Serial.println(http.errorToString(httpCode));

        }

        Serial.println(
            "Meting blijft klaarstaan voor een nieuwe poging."
        );

    }

    http.end();

    Serial.println("--- EINDE DATABASE VERBINDING ---\n");
}

// ==========================================
// COMMANDO VERSTUREN EN ACK CONTROLEREN
// ==========================================

bool verstuurCommando(String commando) {

    commando.trim();

    // Controleren of het commando geldig is

    if (commando != "CMD;LIGHT;1" &&
        commando != "CMD;LIGHT;0" &&
        commando != "CMD;WATER;1" &&
        commando != "CMD;WATER;0" &&
        commando != "CMD;ROOF;OPEN" &&
        commando != "CMD;ROOF;CLOSE") {

        laatsteCommandoFout = "Ongeldig commando";

        laatsteCommandoStatus = "Fout";

        Serial.println(laatsteCommandoFout);

        return false;
    }

    if (commandoBezig) {

        laatsteCommandoFout =
            "Er wordt al een ander commando verwerkt.";

        laatsteCommandoStatus = "Fout";

        return false;
    }

    commandoBezig = true;

    laatsteCommando = commando;
    laatsteACK = "";
    laatsteCommandoFout = "";

    laatsteCommandoStatus = "Wachten op bevestiging";

    // Verwachte ACK bepalen

    String verwachtACK =
        "ACK;" + commando.substring(4);

    // Commando versturen

    LoRa.println(commando);

    Serial.println("==========================");
    Serial.print("Commando verzonden: ");
    Serial.println(commando);

    Serial.println("Wachten op ACK...");

    unsigned long start = millis();

    bool opnieuwVerzonden = false;

    // Maximaal 3 seconden wachten

    while (millis() - start < 3000) {

        verwerkLoRa();

        // Juiste ACK ontvangen?

        if (laatsteACK == verwachtACK) {

            Serial.println("ACK succesvol ontvangen!");

            Serial.print("Bevestiging: ");
            Serial.println(laatsteACK);

            laatsteCommandoStatus = "Bevestigd";

            commandoBezig = false;

            return true;
        }

        // Na 1,5 seconde opnieuw proberen

        if (!opnieuwVerzonden &&
            millis() - start >= 1500) {

            Serial.println(
                "Geen ACK ontvangen. Opnieuw verzenden..."
            );

            LoRa.println(commando);

            opnieuwVerzonden = true;
        }

        delay(1);
    }

    // Geen ACK ontvangen

    laatsteCommandoFout =
        "Geen bevestiging ontvangen binnen 3 seconden.";

    laatsteCommandoStatus = "Geen bevestiging";

    Serial.println("FOUT: ACK niet ontvangen!");

    commandoBezig = false;

    return false;
}

// ==========================================
// WEBSITE
// ==========================================


// ==========================================
// HISTORISCHE METINGEN OPHALEN
// ==========================================

void geefHistoriek() {

    if (WiFi.status() != WL_CONNECTED) {
        server.send(503, "application/json",
                    "{\"fout\":\"WiFi niet verbonden\"}");
        return;
    }

    HTTPClient http;

    if (!http.begin(databaseURL)) {
        server.send(500, "application/json",
                    "{\"fout\":\"Verbinding mislukt\"}");
        return;
    }

    http.setTimeout(5000);

    int httpCode = http.GET();

    if (httpCode == 200) {

        String antwoord = http.getString();

        server.send(200, "application/json", antwoord);

    } else {

        Serial.print("Historiek ophalen mislukt: ");
        Serial.println(httpCode);

        server.send(502, "application/json",
                    "{\"fout\":\"Database niet bereikbaar\"}");
    }

    http.end();
}

// ==========================================
// WEBSITE - SMART GREENHOUSE DASHBOARD
// ==========================================

void toonWebsite() {

    String html = R"rawliteral(
<!DOCTYPE html>
<html lang="nl">

<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1">

<title>Smart Greenhouse</title>

<style>

* {
    box-sizing: border-box;
}

body {
    font-family: Arial, sans-serif;
    background: #eef3ed;
    margin: 0;
    color: #26352a;
}

header {
    background: #245c35;
    color: white;
    padding: 25px 15px;
    text-align: center;
}

header h1 {
    margin: 0;
    font-size: 28px;
}

header p {
    margin: 8px 0 0;
    color: #dcebdd;
}

.container {
    max-width: 1100px;
    margin: auto;
    padding: 20px;
}

.grid {
    display: grid;
    grid-template-columns: repeat(auto-fit, minmax(220px, 1fr));
    gap: 16px;
}

.kaart {
    background: white;
    padding: 20px;
    border-radius: 12px;
    box-shadow: 0 2px 8px #0001;
    margin-bottom: 18px;
}

.sensorTitel {
    color: #657568;
    font-size: 14px;
    margin-bottom: 12px;
}

.waarde {
    font-size: 32px;
    font-weight: bold;
    color: #245c35;
}

.eenheid {
    color: #777;
    font-size: 13px;
    margin-top: 5px;
}

h2 {
    color: #245c35;
    margin-top: 0;
}

h3 {
    color: #344b38;
    margin-top: 22px;
}

.statusbox {
    background: #f1f5f0;
    padding: 14px;
    border-radius: 8px;
    margin-top: 12px;
}

.status {
    font-weight: bold;
}

button {
    padding: 12px 17px;
    margin: 5px;
    border: none;
    border-radius: 7px;
    background: #31834a;
    color: white;
    font-size: 14px;
    cursor: pointer;
}

button:hover {
    background: #245c35;
}

button:disabled {
    background: #999;
    cursor: wait;
}

.chartContainer {
    position: relative;
    width: 100%;
    height: 240px;
}

canvas {
    width: 100%;
    height: 100%;
    display: block;
}

.chartInfo {
    color: #777;
    font-size: 12px;
    margin-top: 8px;
}

#melding {
    min-height: 20px;
    font-weight: bold;
}

.verbindingsrij {
    display: flex;
    justify-content: space-between;
    align-items: center;
    gap: 10px;
}

.punt {
    width: 10px;
    height: 10px;
    border-radius: 50%;
    display: inline-block;
    margin-right: 7px;
    background: #999;
}

@media(max-width: 500px) {

    .container {
        padding: 12px;
    }

    .waarde {
        font-size: 27px;
    }

    button {
        width: 100%;
        margin: 5px 0;
    }

}

</style>
</head>

<body>

<header>
    <h1>Smart Greenhouse</h1>
    <p>Monitoring en bediening van de serre</p>
</header>

<div class="container">

    <!-- ACTUELE SENSORWAARDEN -->

    <div class="grid">

        <div class="kaart">
            <div class="sensorTitel">BODEMVOCHT</div>
            <div class="waarde" id="bodem">--</div>
            <div class="eenheid">ADC-waarde</div>
        </div>

        <div class="kaart">
            <div class="sensorTitel">LICHTSTERKTE</div>
            <div class="waarde" id="licht">--</div>
            <div class="eenheid">lux</div>
        </div>

        <div class="kaart">
            <div class="sensorTitel">TEMPERATUUR</div>
            <div class="waarde" id="temperatuur">--</div>
            <div class="eenheid">°C</div>
        </div>

    </div>

    <!-- VERBINDING -->

    <div class="kaart">

        <h2>Systeemstatus</h2>

        <div class="verbindingsrij">
            <span>LoRa-verbinding</span>
            <span class="status" id="verbinding">
                Controleren...
            </span>
        </div>

        <div class="verbindingsrij">
            <span>Ontvangen berichten</span>
            <b id="berichten">0</b>
        </div>

        <div class="verbindingsrij">
            <span>Database</span>
            <span class="status" id="databaseStatus">
                Controleren...
            </span>
        </div>

    </div>

    <!-- HISTORISCHE GRAFIEKEN -->

    <div class="kaart">

        <h2>Historische metingen</h2>

        <p class="chartInfo" id="historiekStatus">
            Historische gegevens ophalen...
        </p>

        <h3>Bodemvocht</h3>
        <div class="chartContainer">
            <canvas id="grafiekBodem"></canvas>
        </div>

        <h3>Lichtsterkte</h3>
        <div class="chartContainer">
            <canvas id="grafiekLicht"></canvas>
        </div>

        <h3>Temperatuur</h3>
        <div class="chartContainer">
            <canvas id="grafiekTemperatuur"></canvas>
        </div>

        <p class="chartInfo">
            Grafieken tonen de laatste 100 opgeslagen metingen.
        </p>

    </div>

    <!-- BEDIENING -->

    <div class="kaart">

        <h2>Bediening</h2>

        <h3>Verlichting</h3>

        <button onclick="commando('CMD;LIGHT;1', this)">
            Licht AAN
        </button>

        <button onclick="commando('CMD;LIGHT;0', this)">
            Licht UIT
        </button>

        <h3>Waterindicatie</h3>

        <button onclick="commando('CMD;WATER;1', this)">
            Water AAN
        </button>

        <button onclick="commando('CMD;WATER;0', this)">
            Water UIT
        </button>

        <h3>Dakluik</h3>

        <button onclick="commando('CMD;ROOF;OPEN', this)">
            Dakluik OPEN
        </button>

        <button onclick="commando('CMD;ROOF;CLOSE', this)">
            Dakluik SLUIT
        </button>

        <div class="statusbox">
            <b>Status laatste commando:</b>
            <p id="commandoStatus">
                Nog geen commando verstuurd
            </p>
        </div>

        <p id="melding"></p>

    </div>

</div>

<script>

// ==========================================
// ACTUELE SENSORWAARDEN
// ==========================================

async function updateData() {

    try {

        const response = await fetch('/data', {
            cache: 'no-store'
        });

        if (!response.ok) {
            throw new Error('Serverfout');
        }

        const data = await response.json();

        document.getElementById('bodem').innerText =
            data.bodemvocht;

        document.getElementById('licht').innerText =
            Number(data.licht).toFixed(1);

        document.getElementById('temperatuur').innerText =
            Number(data.temperatuur).toFixed(1);

        const verbinding =
            document.getElementById('verbinding');

        verbinding.innerText =
            data.verbonden ? 'Verbonden' : 'Geen verbinding';

        verbinding.style.color =
            data.verbonden ? 'green' : 'red';

        document.getElementById('berichten').innerText =
            data.berichten;

        const status =
            document.getElementById('commandoStatus');

        status.innerText = data.commandoStatus;

        status.style.color =
            data.commandoStatus === 'Bevestigd'
            ? 'green'
            : data.commandoStatus === 'Geen bevestiging'
            ? 'red'
            : '#555';

    }

    catch(error) {

        document.getElementById('verbinding').innerText =
            'Server niet bereikbaar';

        document.getElementById('verbinding').style.color =
            'red';
    }
}

// ==========================================
// GRAFIEK TEKENEN
// ==========================================

function tekenGrafiek(canvasId, data, sleutel, eenheid, titel) {

    const canvas = document.getElementById(canvasId);
    const ctx = canvas.getContext('2d');

    const breedte = canvas.clientWidth;
    const hoogte = canvas.clientHeight;

    const verhouding = window.devicePixelRatio || 1;

    canvas.width = breedte * verhouding;
    canvas.height = hoogte * verhouding;

    ctx.setTransform(verhouding, 0, 0, verhouding, 0, 0);

    ctx.clearRect(0, 0, breedte, hoogte);

    const punten = data
        .filter(m => Number.isFinite(Number(m[sleutel])))
        .map(m => Number(m[sleutel]));

    if (punten.length < 2) {

        ctx.fillStyle = '#777';
        ctx.font = '14px Arial';
        ctx.fillText('Nog onvoldoende gegevens', 10, 30);

        return;
    }

    const links = 48;
    const rechts = 12;
    const boven = 15;
    const onder = 32;

    const grafiekBreedte = breedte - links - rechts;
    const grafiekHoogte = hoogte - boven - onder;

    let minimum = Math.min(...punten);
    let maximum = Math.max(...punten);

    if (minimum === maximum) {
        minimum -= 1;
        maximum += 1;
    }

    const marge = (maximum - minimum) * 0.1;

    minimum -= marge;
    maximum += marge;

    // Achtergrond en horizontale lijnen

    ctx.strokeStyle = '#e2e8e2';
    ctx.lineWidth = 1;

    ctx.fillStyle = '#777';
    ctx.font = '11px Arial';
    ctx.textAlign = 'right';

    for (let i = 0; i <= 4; i++) {

        const y = boven + (grafiekHoogte * i / 4);

        const waarde =
            maximum - ((maximum - minimum) * i / 4);

        ctx.beginPath();
        ctx.moveTo(links, y);
        ctx.lineTo(breedte - rechts, y);
        ctx.stroke();

        ctx.fillText(
            waarde.toFixed(1),
            links - 6,
            y + 4
        );
    }

    // Meetpunten verbinden

    ctx.beginPath();

    punten.forEach((waarde, index) => {

        const x =
            links + index / (punten.length - 1) * grafiekBreedte;

        const y =
            boven + (maximum - waarde) /
            (maximum - minimum) * grafiekHoogte;

        if (index === 0) {
            ctx.moveTo(x, y);
        } else {
            ctx.lineTo(x, y);
        }
    });

    ctx.strokeStyle = '#31834a';
    ctx.lineWidth = 2.5;
    ctx.stroke();

    // Eerste en laatste tijdstip

    ctx.fillStyle = '#777';
    ctx.font = '10px Arial';
    ctx.textAlign = 'left';

    const eerste = new Date(data[0].tijdstip);
    const laatste = new Date(data[data.length - 1].tijdstip);

    ctx.fillText(
        eerste.toLocaleTimeString('nl-BE'),
        links,
        hoogte - 8
    );

    ctx.textAlign = 'right';

    ctx.fillText(
        laatste.toLocaleTimeString('nl-BE'),
        breedte - rechts,
        hoogte - 8
    );
}

// ==========================================
// HISTORISCHE DATA OPHALEN
// ==========================================

async function updateHistoriek() {

    const status =
        document.getElementById('historiekStatus');

    try {

        const response = await fetch('/history', {
            cache: 'no-store'
        });

        if (!response.ok) {
            throw new Error('Database niet bereikbaar');
        }

        const data = await response.json();

        if (!Array.isArray(data)) {
            throw new Error('Ongeldige databasegegevens');
        }

        // Database geeft nieuwste eerst.
        // Grafiek moet oudste eerst tonen.

        data.reverse();

        tekenGrafiek(
            'grafiekBodem',
            data,
            'bodemvocht',
            '',
            'Bodemvocht'
        );

        tekenGrafiek(
            'grafiekLicht',
            data,
            'licht',
            'lux',
            'Licht'
        );

        tekenGrafiek(
            'grafiekTemperatuur',
            data,
            'temperatuur',
            '°C',
            'Temperatuur'
        );

        status.innerText =
            data.length + ' historische metingen geladen.';

        document.getElementById('databaseStatus').innerText =
            'Verbonden';

        document.getElementById('databaseStatus').style.color =
            'green';

    }

    catch(error) {

        status.innerText =
            'Historiek niet beschikbaar: ' + error.message;

        document.getElementById('databaseStatus').innerText =
            'Niet bereikbaar';

        document.getElementById('databaseStatus').style.color =
            'red';
    }
}

// ==========================================
// COMMANDO VERSTUREN
// ==========================================

async function commando(waarde, knop) {

    const melding = document.getElementById('melding');

    const status = document.getElementById('commandoStatus');

    knop.disabled = true;

    melding.innerText =
        'Wachten op bevestiging van serre...';

    melding.style.color = '#555';

    status.innerText = 'Wachten op bevestiging...';

    try {

        const response = await fetch('/cmd', {

            method: 'POST',

            headers: {
                'Content-Type': 'text/plain'
            },

            body: waarde
        });

        const tekst = await response.text();

        if (!response.ok) {
            throw new Error(tekst);
        }

        melding.innerText = tekst;
        melding.style.color = 'green';

        status.innerText = 'Bevestigd';
        status.style.color = 'green';

    }

    catch(error) {

        melding.innerText = 'FOUT: ' + error.message;
        melding.style.color = 'red';

        status.innerText = 'Geen bevestiging';
        status.style.color = 'red';
    }

    finally {

        knop.disabled = false;

        updateData();
    }
}

// ==========================================
// AUTOMATISCH VERNIEUWEN
// ==========================================

updateData();
updateHistoriek();

setInterval(updateData, 3000);
setInterval(updateHistoriek, 15000);

window.addEventListener('resize', updateHistoriek);

</script>

</body>
</html>
)rawliteral";

    server.send(200, "text/html", html);
}


// ==========================================
// DATA NAAR WEBSITE
// ==========================================

void geefData() {

    String json = "{";

    json += "\"bodemvocht\":" + String(bodemvocht) + ",";
    json += "\"licht\":" + String(licht, 1) + ",";
    json += "\"temperatuur\":" + String(temperatuur, 1) + ",";

    json += "\"verbonden\":";
    json += serreVerbonden ? "true" : "false";

    json += ",";

    json += "\"berichten\":" + String(aantalBerichten);

    json += ",\"commandoStatus\":\"";
    json += laatsteCommandoStatus;
    json += "\"";

    json += "}";

    server.send(200, "application/json", json);
}

// ==========================================
// WEBSITE COMMANDO ONTVANGEN
// ==========================================

void ontvangWebsiteCommando() {

    if (server.method() != HTTP_POST) {

        server.send(
            405,
            "text/plain",
            "Gebruik POST"
        );

        return;
    }

    String commando = server.arg("plain");

    commando.trim();

    Serial.println("==========================");
    Serial.println("WEBSITE COMMANDO");
    Serial.println(commando);

    if (verstuurCommando(commando)) {

        server.send(
            200,
            "text/plain",
            "Bevestiging ontvangen! De serre heeft het commando verwerkt: " + commando
        );

    }

    else {

        server.send(
            504,
            "text/plain",
            "FOUT: " + laatsteCommandoFout
        );

    }
}

// ==========================================
// DATA PARSER
// ==========================================

String haalWaarde(String bericht, String sleutel) {

    int start = bericht.indexOf(sleutel + "=");

    if (start == -1) {
        return "";
    }

    start += sleutel.length() + 1;

    int einde = bericht.indexOf(';', start);

    if (einde == -1) {
        einde = bericht.length();
    }

    return bericht.substring(start, einde);
}

// ==========================================
// TFT STARTSCHERM
// ==========================================

void toonStartscherm() {

    tft.fillScreen(ST77XX_BLACK);

    tft.setTextWrap(false);

    tft.setTextColor(ST77XX_GREEN);
    tft.setTextSize(2);

    tft.setCursor(5, 5);
    tft.println("SMART SERRE");

    tft.drawFastHLine(
        5, 28, 150, ST77XX_WHITE
    );

    tft.setTextColor(ST77XX_WHITE);
    tft.setTextSize(1);

    tft.setCursor(5, 45);
    tft.println("Wachten op serre...");

}

// ==========================================
// TFT DATA
// ==========================================

void toonData() {

    tft.fillScreen(ST77XX_BLACK);

    tft.setTextWrap(false);

    tft.setTextColor(ST77XX_GREEN);
    tft.setTextSize(2);

    tft.setCursor(5, 5);
    tft.println("SMART SERRE");

    tft.drawFastHLine(
        5, 28, 150, ST77XX_WHITE
    );

    tft.setTextSize(1);

    tft.setTextColor(ST77XX_WHITE);

    tft.setCursor(5, 40);
    tft.print("Bodemvocht: ");

    tft.setTextColor(ST77XX_CYAN);
    tft.print(bodemvocht);

    tft.setTextColor(ST77XX_WHITE);

    tft.setCursor(5, 60);
    tft.print("Licht: ");

    tft.setTextColor(ST77XX_YELLOW);
    tft.print(licht, 1);
    tft.print(" lux");

    tft.setTextColor(ST77XX_WHITE);

    tft.setCursor(5, 80);
    tft.print("Temperatuur: ");

    tft.setTextColor(ST77XX_CYAN);
    tft.print(temperatuur, 1);
    tft.print(" C");

    tft.setTextColor(ST77XX_GREEN);

    tft.setCursor(5, 105);
    tft.print("LoRa: VERBONDEN");

    tft.setTextColor(ST77XX_WHITE);

    tft.setCursor(5, 118);
    tft.print("Berichten: ");
    tft.print(aantalBerichten);

}

// ==========================================
// DATA VERWERKEN
// ==========================================

void verwerkData(String bericht) {

    if (!bericht.startsWith("DATA;")) {

        Serial.println("Onbekend DATA-bericht!");

        return;
    }

    String bodem = haalWaarde(
        bericht, "bodemvocht"
    );

    String lux = haalWaarde(
        bericht, "licht"
    );

    String temp = haalWaarde(
        bericht, "temperatuur"
    );

    if (bodem == "" || lux == "" || temp == "") {

        Serial.println("Onvolledig DATA-bericht!");

        return;
    }

    bodemvocht = bodem.toInt();

    licht = lux.toFloat();

    temperatuur = temp.toFloat();

    aantalBerichten++;

    laatsteOntvangst = millis();

    serreVerbonden = true;

    // Meting klaarzetten voor verzending naar database

    databaseMetingWacht = true;

    Serial.println("-------------------------");

    Serial.println("DATA ONTVANGEN");

    Serial.print("Bodem: ");
    Serial.println(bodemvocht);

    Serial.print("Licht: ");
    Serial.println(licht);

    Serial.print("Temperatuur: ");
    Serial.println(temperatuur);

    toonData();
}

// ==========================================
// LORA ONTVANGST
// ==========================================

void verwerkLoRa() {

    while (LoRa.available()) {

        char c = LoRa.read();

        if (c == '\n') {

            ontvangenBericht[berichtIndex] = '\0';

            String bericht = String(ontvangenBericht);

            bericht.trim();

            if (bericht.startsWith("DATA;")) {

                verwerkData(bericht);

            }

            else if (bericht.startsWith("ACK;")) {

                laatsteACK = bericht;

                Serial.print("ACK ONTVANGEN: ");
                Serial.println(laatsteACK);

            }

            else if (bericht.length() > 0) {

                Serial.print("Onbekend LoRa-bericht: ");
                Serial.println(bericht);

            }

            berichtIndex = 0;
        }

        else if (c != '\r') {

            if (berichtIndex < sizeof(ontvangenBericht) - 1) {

                ontvangenBericht[berichtIndex++] = c;

            }

            else {

                berichtIndex = 0;

                Serial.println("LoRa-buffer vol!");

            }
        }
    }
}

// ==========================================
// WIFI CONTROLEREN
// ==========================================

void controleerWiFi() {

    if (millis() - laatsteWiFiControle < 10000) {
        return;
    }

    laatsteWiFiControle = millis();

    if (WiFi.status() != WL_CONNECTED) {

        Serial.println(
            "WiFi verloren. Opnieuw verbinden..."
        );

        WiFi.disconnect();

        WiFi.begin(ssid, password);

    }
}

// ==========================================
// LORA VERBINDING CONTROLEREN
// ==========================================

void controleerVerbinding() {

    if (serreVerbonden &&
        millis() - laatsteOntvangst > 10000) {

        serreVerbonden = false;

        toonStartscherm();

        tft.setTextColor(ST77XX_RED);
        tft.setCursor(5, 80);
        tft.println("Geen verbinding");

        Serial.println("LoRa verbinding verloren!");

    }
}

// ==========================================
// SETUP
// ==========================================

void setup() {

    Serial.begin(115200);

    // LoRa starten

    LoRa.begin(
        9600,
        SERIAL_8N1,
        LORA_RX,
        LORA_TX
    );

    // TFT starten

    SPI.begin(
        TFT_SCLK,
        -1,
        TFT_MOSI,
        TFT_CS
    );

    tft.initR(INITR_BLACKTAB);

    tft.setRotation(1);

    toonStartscherm();

    // WiFi starten

    WiFi.mode(WIFI_STA);

    WiFi.begin(ssid, password);

    Serial.println("Verbinden met WiFi...");

    unsigned long start = millis();

    while (WiFi.status() != WL_CONNECTED &&
           millis() - start < 15000) {

        delay(250);

        Serial.print(".");

    }

    Serial.println();

    if (WiFi.status() == WL_CONNECTED) {

        Serial.println("WiFi verbonden!");

        Serial.print("ESP32 IP-adres: ");

        Serial.println(WiFi.localIP());

    }

    else {

        Serial.println("WiFi nog niet verbonden.");

    }

    // Webserver instellen

    server.on("/", HTTP_GET, toonWebsite);

    server.on("/data", HTTP_GET, geefData);

    server.on("/history", HTTP_GET, geefHistoriek);

    server.on(
        "/cmd",
        HTTP_POST,
        ontvangWebsiteCommando
    );

    server.begin();

    Serial.println("Webserver gestart!");

    Serial.println("=========================");
    Serial.println("SMART SERRE SERVER");
    Serial.println("=========================");

}

// ==========================================
// LOOP
// ==========================================

void loop() {

    // Website bedienen

    server.handleClient();

    // LoRa berichten verwerken

    verwerkLoRa();

    // Meting naar Raspberry Pi versturen indien nodig

    stuurMetingNaarDatabase();

    // WiFi controleren

    controleerWiFi();

    // LoRa verbinding controleren

    controleerVerbinding();

    // Serial Monitor commando's

    if (Serial.available()) {

        String commando =
            Serial.readStringUntil('\n');

        commando.trim();

        if (commando.length() > 0) {

            verstuurCommando(commando);

        }
    }
}
