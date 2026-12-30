# ESP32-S3-DevKitC-1 N16R8 bağlantı şeması

Bu belge, Yankivo'nun **ESP32-S3-DevKitC-1-N16R8** kartına geçişi için hedef pin haritasıdır.
Mevcut ESP32-WROOM/NodeMCU-32S + Google AIY Voice HAT V1 bağlantısı
[README.md](README.md) içinde tarihsel referans olarak korunur; bu dosyadaki pinler S3 kartı için
yenidir ve **yazılım pin sabitleri henüz bu branch'te değiştirilmemiştir** (aşağıdaki "Yazılım
durumu" bölümüne bakın).

Şema kaynağı: `hardware/esp32-s3-devkitc-1-n16r8-pinout.svg` (tarayıcıda açılabilir, harici
varlık kullanmaz).

## 0. Referans görseller

- [esp32-s3-devkitc-1-n16r8-pin-definitions.jpg](esp32-s3-devkitc-1-n16r8-pin-definitions.jpg) —
  ESP32-S3-DevKitC-1 N16R8 kartının pin tanımları (J1/J3 sırası ve işlev etiketleri).
- [aiy-voice-hat-raspberry-pi-40pin-header.jpg](aiy-voice-hat-raspberry-pi-40pin-header.jpg) —
  Google AIY Voice HAT V1 40 pin başlığının fiziksel pin numaraları.

Bu görseller bağlantı şemasının okunmasına yardımcı referanslardır; kart üzerindeki silkscreen
ve `README.md` içindeki güvenlik kuralları esastır.

## 1. Ses yolu (mevcut Voice HAT V1 kablolaması korunarak)

S3'te GPIO22 ve GPIO25 bulunmadığı için I2S sinyalleri aşağıdaki S3 GPIO'larına taşınır. Sinyal
yönleri ve HAT fiziksel pin numaraları değişmez.

| Sinyal | Yeni S3 GPIO | DevKitC başlık pini | Voice HAT V1 fiziksel pini | Yön |
| --- | ---: | --- | ---: | --- |
| I2S `BCLK` (bit saati) | **GPIO15** | J1-8 | 12 | S3 → HAT |
| I2S `LRCLK` / `WS` | **GPIO16** | J1-9 | 35 | S3 → HAT |
| I2S `DOUT` (S3 → MAX98357A) | **GPIO17** | J1-10 | 40 | S3 → HAT |
| I2S `DIN` (mikrofon → S3) | **GPIO18** | J1-11 | 38 | HAT → S3 |
| `AMP_ENABLE` (MAX98357A SD/EN) | **GPIO21** | J3-18 | 36 | S3 → HAT |
| 3V3 | 3V3 | J1-1 veya J1-2 | 17 | Güç |
| 5 V besleme | 5V | J1-21 | 2 **veya** 4 (yalnız biri) | Güç |
| GND | GND | J1-22 / J3-1 / J3-21 / J3-22 | 6 | Güç |

- **DIN seçimi:** S3'te 30 pinli ESP32'deki gibi "yalnız giriş" GPIO kısıtı yoktur; GPIO15–18 ve
  GPIO21 normal çift yönlü GPIO'lardır (5 V toleranslı değildir). Yine de I2S yönleri yazılımda
  açıkça atanır.
- **PSRAM/flash ayrılmış pinler kullanılmaz:** N16R8'de dahili flash ve Octal PSRAM GPIO26–32 ile
  GPIO33–37'yi kullanır; bu şemada bu pinlere sinyal atanmamıştır.
- **Strapping/buton/LED pinleri kullanılmaz:** GPIO0 (BOOT), GPIO3, GPIO45, GPIO46 ve kart
  üzerindeki RGB LED bu şemadan dışarıda bırakılmıştır. RGB LED v1.1 kartta GPIO38, ilk revizyonda
  GPIO48'dir; iki pin de boş bırakılır. Durum LED'i gerekirse kart üzerindeki adreslenebilir RGB
  LED kullanılır (ayrı LED kablosu gerekmez).
- **Yön ve seviye:** BCLK/LRCLK/DOUT ve AMP_ENABLE S3 çıkışıdır; DIN mikrofon girişidir.
  AMP_ENABLE için MAX98357A'nın SD_MODE aktif seviyesi ve kart revizyonundaki devre (pull-up/pull-down)
  ilk açılışta ölçülerek doğrulanmalıdır; önyükleme sırasında amplifikatörün kapalı kalması gerekir.
- **Güvenlik:** Tüm kablolama güç kapalıyken yapılır; tek 5 V/USB besleme kullanılır; `SPKR_L-`
  asla GND'ye bağlanmaz; MAX98357A BTL çıkışları hoparlörün iki terminaline ayrı ayrı gider.
  3.3 V mantık pinlerine 5 V uygulanmaz.

### Wokwi uyumlu basit bağlantı (S3 + MAX98357A + I2S mikrofon)

Voice HAT yerine ayrık MAX98357A ve I2S MEMS mikrofon modülü ile eşdeğer bağlantı:

| MAX98357A / mikrofon pini | S3 GPIO | DevKitC pini |
| --- | ---: | --- |
| MAX98357A `BCLK` | GPIO15 | J1-8 |
| MAX98357A `LRC` / `WS` | GPIO16 | J1-9 |
| MAX98357A `DIN` | GPIO17 | J1-10 |
| MAX98357A `SD` (mod. SD_MODE, varsayılan açık) | GPIO21 | J3-18 |
| MAX98357A `VIN` | 5V veya 3V3 (modüle göre) | J1-21 / J1-1 |
| MAX98357A `GND` | GND | J1-22 |
| I2S mikrofon `SCK` / `BCLK` | GPIO15 | J1-8 |
| I2S mikrofon `WS` / `LRCLK` | GPIO16 | J1-9 |
| I2S mikrofon `SD` / `DOUT` | GPIO18 | J1-11 |
| I2S mikrofon `L/R` | GND (sol kanal = slot 0) | — |

Not: Voice HAT V1'in mikrofon kartı kendi slot/phase ayarına sahiptir; ayrık I2S mikrofon
kullanılıyorsa `L/R` pini ile slot 0 seçimi doğrulanmalıdır.

## 2. DevKitC-1 N16R8 başlık pinleri (J1 / J3)

Resmi ESP32-S3-DevKitC-1 v1.1 belgesindeki iki başlık sırası (kart üzerindeki numaralandırma):

| Başlık | Pin | Etiket | Bu projede kullanım |
| --- | ---: | --- | --- |
| J1 | 1 | 3V3 | 3.3 V güç |
| J1 | 2 | 3V3 | 3.3 V güç |
| J1 | 3 | RST / EN | — |
| J1 | 4 | GPIO4 | boş |
| J1 | 5 | GPIO5 | boş |
| J1 | 6 | GPIO6 | boş |
| J1 | 7 | GPIO7 | boş |
| J1 | 8 | GPIO15 | I2S BCLK (HAT pin 12) |
| J1 | 9 | GPIO16 | I2S LRCLK/WS (HAT pin 35) |
| J1 | 10 | GPIO17 | I2S DOUT (HAT pin 40) |
| J1 | 11 | GPIO18 | I2S DIN (HAT pin 38) |
| J1 | 12 | GPIO8 | boş |
| J1 | 13 | GPIO3 | boş (strapping) |
| J1 | 14 | GPIO46 | boş (strapping) |
| J1 | 15 | GPIO9 | boş |
| J1 | 16 | GPIO10 | boş |
| J1 | 17 | GPIO11 | boş |
| J1 | 18 | GPIO12 | boş |
| J1 | 19 | GPIO13 | boş |
| J1 | 20 | GPIO14 | boş |
| J1 | 21 | 5V | HAT 5 V (HAT pin 2 veya 4) |
| J1 | 22 | GND | Ortak GND |
| J3 | 1 | GND | Ortak GND |
| J3 | 2 | TX / GPIO43 | USB-UART TX (seri log) |
| J3 | 3 | RX / GPIO44 | USB-UART RX (seri log) |
| J3 | 4 | GPIO1 | boş |
| J3 | 5 | GPIO2 | boş |
| J3 | 6 | GPIO42 | boş |
| J3 | 7 | GPIO41 | boş |
| J3 | 8 | GPIO40 | boş |
| J3 | 9 | GPIO39 | boş |
| J3 | 10 | GPIO38 | Kart üstü RGB LED (v1.1) |
| J3 | 11 | GPIO37 | kullanılmaz (Octal PSRAM) |
| J3 | 12 | GPIO36 | kullanılmaz (Octal PSRAM) |
| J3 | 13 | GPIO35 | kullanılmaz (Octal PSRAM) |
| J3 | 14 | GPIO0 | BOOT butonu (fabrika sıfırlama) |
| J3 | 15 | GPIO45 | boş (strapping) |
| J3 | 16 | GPIO48 | boş (v1.0'da RGB LED) |
| J3 | 17 | GPIO47 | boş |
| J3 | 18 | GPIO21 | AMP_ENABLE (HAT pin 36) |
| J3 | 19 | GPIO20 | boş (USB D+) |
| J3 | 20 | GPIO19 | boş (USB D-) |
| J3 | 21 | GND | Ortak GND |
| J3 | 22 | GND | Ortak GND |

Not: Kart üzerindeki USB-UART köprüsü TX/RX hattını ve USB-C "UART" soketini, yerel USB-C "USB"
soketi ise GPIO19/20 (USB_D-/USB_D+) hattını kullanır; bu pinlere kablo takılmaz. GPIO26–32 ve
GPIO33–37 flash/PSRAM'e ayrılmıştır. Kart revizyon farkı: RGB LED v1.1'de GPIO38, ilk revizyonda
GPIO48'dir; iki pin de bu projede kullanılmaz.

## 3. Yazılım durumu (bu branch'te henüz yapılmadı)

Bu branch yalnızca donanım planı/şemasını ekler. S3'e geçiş için sonraki adımlarda gerekenler:

- `firmware/main/include/board.h`: `YANKIVO_GPIO_BCLK=15`, `LRCLK=16`, `DOUT=17`, `DIN=18`,
  `AMP_ENABLE=21` olarak güncellenmeli.
- `firmware/sdkconfig.defaults`: hedef `esp32s3`, 16 MB flash (N16R8), Octal PSRAM etkinleştirme
  ve platforma göre flash/PSRAM ayarları; `partitions.csv` 16 MB'a göre gözden geçirilmeli.
- `firmware/main/wake.c`, `wake_heap_compat.c` ve `wake_model_info.c`: S3'te PSRAM mevcut olduğu
  için ESP32'ye özgü PSRAM yok sayan uyumluluk sarmalayıcıları yeniden değerlendirilmeli; WakeNet
  modeli ve AFE/PSRAM yolu S3 için test edilmeli.
- `firmware/main/audio.c`: I2S 48 kHz stereo 32-bit Philips formatı S3 I2S'te de aynıdır; AMP_ENABLE
  aktif seviyesi ve `board_is_boot_pressed()` GPIO0 davranışı doğrulanmalı.
- USB-C soketleri: S3 DevKitC-1'de "USB" soketi GPIO19/20 (USB-Serial/JTAG) ve "UART" soketi
  USB-UART köprüsüdür; seri log/programlama için hangi soketin kullanıldığı test edilmeli.

## 4. Doğrulama listesi

- [ ] Kart üzerindeki silkscreen ile J1/J3 pin numaraları doğrulandı (v1.1 belgesiyle).
- [ ] Güç kapalıyken tüm kablolar kontrol edildi; 5V-GND ve 3V3-GND kısa devresi yok.
- [ ] `SPKR_L-` GND'ye bağlı değil; hoparlör BTL çıkışlarına ayrı bağlandı.
- [ ] I2S BCLK/LRCLK/DOUT/DIN ve AMP_ENABLE pinleri yukarıdaki tabloyla uyumlu.
- [ ] İlk açılışta seri log alınabiliyor ve AMP_ENABLE boot sırasında düşük kalıyor.
- [ ] WakeNet modeli ve STT/LLM/TTS turu S3 üzerinde fiziksel olarak test edildi (ayrı kabul).
