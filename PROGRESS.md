# MCPWatch — İlerleme Kaydı

Son güncelleme: 2026-11-25 · Firmware sürümü: `v1.00` (`main/version.h`)

## 1. Projenin amacı

Waveshare **ESP32-S3-Touch-AMOLED-2.06** akıllı saat için özel firmware. Ana fikir **"Bilekteki onay"**:
Claude (Claude Code / Claude Desktop), bir karar ya da kısa cevap gerektiğinde kullanıcıya bileğindeki
saatten ulaşır. Saat, içinde çalışan bir **MCP (Model Context Protocol) sunucusu** ile Claude'a araç sunar;
kullanıcı soruyu saatte görür, butonla ya da klavyeyle cevaplar.

Proje aynı zamanda bir makale örneği olarak geliştiriliyor (diyagram: `~/Desktop/orin2/mcp_saat_diyagram.svg/.png`).

Temel kısıt: **Mac'e hiçbir şey kurulmaz, her şey saatin içindedir.** Mac tarafındaki yardımcılar yalnızca
macOS'un yerleşik araçlarını kullanır (Python standart kütüphanesi, Swift, caffeinate).

### Sistemin temel bileşenleri
1. **MCP sunucusu** (saatte) — `POST /mcp`, HTTP üzerinden JSON-RPC 2.0, `Authorization: Bearer <token>`.
2. **Araçlar** — `ask_choice` (mesaj + 1–4 buton), `ask_text` (mesaj + Türkçe klavye),
   `live_listen_start(minutes)` / `live_listen_stop` (mikrofonu sessizce aç/kapat).
3. **Kullanıcı arayüzü** — soru ekranı, butonlar, klavye; titreşim, zil, mors sesi; kadran satırı ve kule animasyonu.
4. **Kuyruk (Mac)** — `mac/saat_kuyruk.py`; saat uykudayken soruları bekletir.
5. **İstemciler** — Claude Code (doğrudan HTTP MCP), Claude Desktop (`mac/saat_mcp_kopru.py` stdio köprüsü).
6. **Ağ ve güvenlik** — internete açık olmayan ev Wi-Fi'ı, Bearer token, canlı dinleme ve dosyalar için PIN.

## 2. Donanım ve pin ayarları

| Parça | Yonga | Not |
|---|---|---|
| MCU | ESP32-S3, 16 MB flash (QIO), Octal PSRAM 80 MHz | 240 MHz |
| Ekran | 410×502 AMOLED, CO5300 / SH8601 sürücü, QSPI | köşeler ~100 px yarıçaplı (ölçüldü) |
| Dokunmatik | FT3168 (ft5x06 sürücüsü) | |
| PMIC | AXP2101 | XPowersLib ile |
| RTC | PCF85063A | |
| IMU | QMI8658 | bilek kaldırma, su terazisi |
| Ses çıkışı | ES8311 codec + amfi | |
| Mikrofon | ES7210 ADC | Walkie / canlı dinleme |
| Titreşim motoru | NPN üzerinden | |

| İşlev | GPIO |
|---|---|
| I2C SCL / SDA | 14 / 15 |
| I2S MCLK / SCLK / LCLK | 16 / 41 / 45 |
| I2S DOUT / DSIN | 40 / 42 |
| Güç amfisi (PA) | 46 |
| LCD CS / PCLK | 12 / 11 |
| LCD DATA0–3 | 4, 5, 6, 7 |
| LCD RST | 8 |
| Dokunmatik RST / INT | 9 / 38 |
| SD D0 / CMD / CLK | 3 / 1 / 2 |
| Titreşim motoru | 18 (yüksek = açık) |
| BOOT tuşu | 0 |
| LCD arka ışık | yok (AMOLED, parlaklık komutla) |

**Bölümleme** (`partitions.csv`): `nvs` 0x9000 (24 KB), `phy_init` 4 KB, `factory` 8 MB, `storage` (FAT) 7 MB.

Orijinal fabrika flash yedeği: `backup/orijinal_flash_32MB.bin` (depoda değil, `.gitignore`).

## 3. Kullanılan kütüphaneler ve sürümler

| Bileşen | Sürüm |
|---|---|
| ESP-IDF | 6.1.0 |
| LVGL (`lvgl/lvgl`) | 9.5.0 |
| `espressif/esp_lvgl_port` | 2.9.0 |
| `waveshare/esp32_s3_touch_amoled_2_06` (BSP) | 2.0.0 |
| `waveshare/pcf85063a` | 2.x |
| `espressif/esp_codec_dev` | 1.5.11 |
| `espressif/esp_lcd_touch` | 1.2.1 |
| `espressif/esp_io_expander` | 1.2.1 |
| `espressif/usb` | 1.6.1 |
| `espressif/mdns` | 1.15.1 |
| `espressif/cjson` | 1.7.19~2 |
| `components/XPowersLib` | depoda yerel kopya (AXP2101) |
| `components/wrist_wake` | 1.0.0 — kendi kütüphanemiz: derin uyku, bilek kaldırma, tuş/zamanlayıcı uyanması (`waveshare/qmi8658` 2.0.1'e bağlı). Host testleri: `components/wrist_wake/test/host/run_tests.sh` |
| Font | TeX Gyre Adventor Bold (GUST lisansı, tam Türkçe) + Montserrat simge yedeği, LVGL Tiny TTF |

Kesin sürümler `dependencies.lock` dosyasındadır.

Önemli `sdkconfig` seçenekleri: `CONFIG_SPIRAM=y` (Octal), `CONFIG_LV_USE_CUSTOM_MALLOC=y` (LVGL PSRAM'de),
`CONFIG_LV_USE_SNAPSHOT=y` (ekran görüntüsü), `CONFIG_LWIP_DHCP_RESTORE_LAST_IP=y` (hızlı yeniden bağlanma),
`CONFIG_HTTPD_WS_SUPPORT=y` (Walkie WebSocket), `CONFIG_BOOTLOADER_SKIP_VALIDATE_IN_DEEP_SLEEP=y`, NimBLE açık.

## 4. Özellikler (bugünkü durum)

- **Kadran "STATION LOG"** (`directives_face.c`): ad/değer sütunları; arka planda Wardenclyffe kulesi mavi
  kopya çizimi (`face_bg565.c`, `face_bg_lit565.c`), üstünde durum güdümlü animasyon (`tower_anim.c`).
- **Kule animasyonu** gerçek durumu gösterir:
  - soru geldi → yıldırım, halkalar, kırmızı noktalar merdivenden iner
  - cevap bekleniyor → kubbe kırmızı nabız atar
  - cevap gitti → noktalar tırmanır, halkalar uçar
  - kuyruk kontrolü → kıvılcımlar
  - canlı dinleme → sürekli halka yayını
  - gerçek bağlantı sorunu → karanlık kubbe, zayıf kıvılcım (NO LINK)
  - boşta → 15 sn'de bir yayın halkası (saat başı çift), 3–7 sn'de kıvılcım, 20 sn'de mavi şarj,
    tarama bandı (6 sn süpürme + 8 sn ara); 18:00–06:00 yıldızlar ve uzak şimşek
- **Masaüstü uygulamaları**: Time (alarm, kronometre, geri sayım, hatırlatıcı; üstte SS:DD:ss), Info, Settings,
  Files (SD + flash gezgini, BMP önizleme, PIN'li web dosya sunucusu), Walkie (saat mikrofonu → tarayıcı),
  Level (mavi cam su terazisi), MCP.
- **İkonlar**: ARGB8888 doğal renkli; yarı saydam cam daire + sol üst parlama; gölge yok.
- **MCP menüsü**: Server, Connection, Tools, Recent calls, Check messages (aralık 1/3/5/10/15/30/60 dk),
  Check messages now, Sleep between checks, Set timer / Cancel timer, New token.
- **Zamanlı sessiz uyanma**: derin uykudan zamanlayıcıyla karanlık ekranla uyanır, kuyruğa bakar,
  mesaj yoksa hemen geri uyur (~5,6 sn uyanık, Wi-Fi ~4,1 sn).
- **System Sounds**: ana ses, sistem sesleri, ekran görüntüsü sesi, MCP sesleri (kontrol sırasında mors "CQ",
  mesaj gelince zil), zamanlı kontrollerde mors (varsayılan kapalı), Test.
- **Ekran görüntüsü**: BOOT 2 sn basılı → `/sdcard/screenshots/DDMMYYYYHHMMSS.bmp` (24-bit), flaş + deklanşör sesi.
- **Developer mode** (Settings): 15 dk altı zamanlı kontrollere izin verir.
- **Mac yardımcıları** (`mac/`):
  - `saat_kuyruk.py` — kuyruk sunucusu, HTTP 8765 (`/ask`, `/pending`, `/answer`), UDP 8766 keşif,
    token `~/.saat_kuyruk_token`, log `~/.saat_kuyruk.log`.
  - `saat_mcp_kopru.py` — Claude Desktop için stdio↔HTTP köprüsü; saati ağda bulur, canlı sesi Mac'te çalar.
  - `saat_dinle.swift` — canlı dinleme oynatıcısı: `saat_dinle <ip> <pin> [--gain 3] [--record f.wav]`
    (derlemek için: `swiftc -O saat_dinle.swift -o saat_dinle`; ikili dosya depoda yok).
- **Arşiv** (`arsiv/`): Rüzgar Yükseliyor teması (geri dönüş: `arsiv/tema_ruzgar_yukseliyor/README.md`),
  Wardenclyffe arka plan üreteci, ev gözcüsü (Guard, CSI hareket algılama), MCP su terazisi servisi, cetvel.

## 5. Alınan kararlar ve nedenleri

| Karar | Neden |
|---|---|
| MCP sunucusu saatin içinde, HTTP JSON-RPC | Mac'e kurulum yok; Claude Code doğrudan bağlanır |
| Bearer token, saatte üretilir (NVS) | Ağdaki herhangi bir cihaz saati sorulamaz/dinleyemez; koda gömülü sır yok |
| Wi-Fi bilgisi saatten girilir (NVS) | Depoda şifre yok; `secrets.h` gerekmiyor (`main/secrets.example.h` yalnızca şablon) |
| Mac'te kuyruk sunucusu | Saat çoğu zaman derin uykuda; soru kaybolmasın diye bekletilir |
| Mac keşfi UDP broadcast ile | Router mDNS'i iletmiyor |
| Claude Desktop için yerel stdio köprüsü | Desktop özel bağlayıcıları 443'te herkese açık HTTPS istiyor; saati internete açmak istemedik |
| Canlı dinleme onaysız, sessiz, ekran kapalı | Mikrofon arazide/ormanda kullanılabilir; ses ya da ışık hayvanları ürkütür |
| Canlı dinleme Mac'te Swift ile çalınır | Tarayıcı şartı kalksın; kurulum gerektirmeyen yerleşik araç |
| 15 dk altı zamanlı uyku yalnızca Developer mode'da | Sık uyanma pili tüketir; test için açık kapı |
| Set timer butonu ile onay | Seçimler beklemede kalsın, ne zaman kurulduğu net olsun (toast + log) |
| Kendiliğinden (alarm) uyanışta kuyruk kontrolü yok | Kullanıcı uyandırmadıysa gereksiz Wi-Fi/ses olmasın |
| BMP ekran görüntüsü | Dönüştürme/sıkıştırma gerektirmez, saatte önizlemesi kolay |
| Tek font TeX Gyre Adventor Bold | İstenen logo stiline (Avant Garde) en yakın, tam Türkçe karakter, açık lisans |
| İkon dairelerinde gölge/glow yok | Bulanık gölge kaydırmada yırtılmaya yol açıyordu |
| Arka plan LVGL alt katmanında sabit | Kaydırırken arka plan yerinde kalsın, ikonlar cam gibi üstünden geçsin |
| STATION LOG / Wardenclyffe teması | Tesla'nın kablosuz iletim kulesi MCP konseptine uyuyor; animasyon gerçek durumu anlatıyor |
| Eski tema silinmedi, arşivlendi | Geri dönme ihtimali |
| File Server ve Walkie bağımsız | Biri açılınca diğeri açılmasın; kapalıyken çıkışta soru sorulmasın |
| `wrist_wake` ayrı bileşen, depoda `components/` altında | Depo tek başına derlensin (2026-11-25'te `~/esp/kutuphaneler/`'den taşındı; yedek: `~/esp/kutuphaneler/wrist_wake.yedek_20261125`). İkinci bir proje isterse ayrı depo + submodule |

## 6. Çözülen önemli hatalar

- **Wi-Fi init'te boot loop** — dahili RAM yetmiyordu → LVGL ve mbedTLS ayırmaları PSRAM'e (`lv_mem_psram.c`).
- **LVGL `wait_for_flushing` kilitlenmesi** — esp_lcd SPI işlem sayacı thread-safe değil → panel komutları
  (parlaklık, DISPON/OFF, SLPIN) yalnızca LVGL kilidi tutularak gönderiliyor.
- **WebSocket el sıkışmasında handler çağrılmıyordu (IDF v6)** → `ws_pre/post_handshake_cb`.
- **MCP isteği içinden `file_server_stop` sunucuyu kilitliyordu** → başlat/durdur ana döngüde.
- **XPowersLib hatası** — `setChargerTerminationCurr()` REG 63 yerine REG 62'ye (şarj akımı) yazıyor →
  REG 62/63 doğrudan yazılıyor (200 mA şarj, 25 mA bitiş). Pil yüzdesi voltajdan hesaplanıyor.
- **Tuşa basmak hareket uyanması sayılıyordu** → `wrist_wake` jest kontrolünde tuşu da okuyor.
- **Zamanlayıcıyla uyanınca ekran parlıyordu** — BSP init paneli açıyordu → `display_start(dark)` init'ten
  hemen sonra parlaklık 0 + DISPOFF gönderiyor.
- **Sessiz uyanışta mesaj çekilmeden uyuyordu** → `s_round` meşgul bayrağı; ilk beklemede `!s_now` koşulu.
- **Mors sesi derin uykuyla kesiliyordu** → `alert_sys_busy()` bitene kadar bekleniyor.
- **Deklanşör sesi duyulmuyordu** → amfi için 120 ms sessiz ısınma, daha uzun ses, daha yüksek seviye.
- **Wi-Fi kapalıyken periyodik kontrol hiç çalışmıyordu** → aralık dolunca Wi-Fi açılıyor.
- **"Check on every wake-up" kapalıyken zamanlı uyku başlamıyordu** → zamanlı kontroller bağımsız yapıldı.
- **Kasıtlı Wi-Fi kapalıyken NO LINK görünüyordu** → yalnızca gerçek bağlantı sorununda.
- **Walkie dosya sunucusu ayrılınca sessiz kaldı** (`/api/info` 503) → `/api/auth`.
- **Göz kırpma yaması boştu** — üreteç onluk sayı yazıyor, ayrıştırıcı 0x bekliyordu.
- **Ayarlar sayfası taşması** — `page()` içinde `pad_all`, `pad_bottom`'dan sonra gelip sıfırlıyordu.
- **Depo tek başına derlenmiyordu** — `wrist_wake` depo dışındaydı → `components/wrist_wake`'e taşındı.
- **Saat IP'si değişti (.108 → .109)** → `~/.claude.json` güncellendi; köprü IP'yi kendisi buluyor.
- **Ekran görüntüsü** — `lv_obj_get_ext_draw_size` özel API → kaydırma snapshot boyutundan hesaplanıyor.

## 7. Bilinen sorunlar

- **Level ekranına geçişte yırtılma** (kısmi 50 satırlık tampon + pahalı gölgeler).
- **Kaydırma parmağı takip etmiyor**; hareket bitince sayfa birden kayıyor.
- **Mac uyuyunca kuyruk teslimatı duruyor** (`sleep 1`, `womp 0`); testlerde `caffeinate` kullanıldı.
- **Kuyruk sunucusu Mac açılışında kendiliğinden başlamıyor.**
- **Saat IP'si DHCP ile değişebiliyor** (son: 192.168.1.50); Claude Code yapılandırması sabit IP kullanıyor.
- Pil kapasitesi ve tüketimi ölçülmedi.
- Çift sallama jesti deneysel (FIFO + jiroskop gerekir).

## 8. Sıradaki işler

- [x] `wrist_wake`'i depoya dahil et (derlenebilir depo) — 2026-11-25
- [ ] LaunchAgent: kuyruk sunucusu oturum açılışında başlasın
- [ ] Level geçişindeki yırtılmayı düzelt (gölgeleri kaldır, geçişte güncellemeyi durdur)
- [ ] Parmağı izleyen kaydırma (tileview)
- [ ] Gece / arazi kırmızı modu
- [ ] Router'da saat için DHCP rezervasyonu
- [ ] Makale diyagramının İngilizce sürümü
- [ ] Radar kadranına takvim (önce saatteki alarmlar, sonra Google Takvim)
- [ ] ESP-NOW ile router'sız telsiz
- [ ] Pil kapasitesi ve tüketim ölçümü
