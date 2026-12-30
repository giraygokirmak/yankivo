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

## 3. Yazılım durumu (S3 portu — 2026-12-30)

`n16r8` branch'inde firmware S3 hedefine port edildi ve N16R8 karta flashlandı:

- `firmware/main/include/board.h`: `BCLK=15`, `LRCLK=16`, `DOUT=17`, `DIN=18`, `AMP_ENABLE=21`,
  `BOOT=0`, LED adayı `GPIO38` (v1.1).
- `firmware/sdkconfig.defaults`: `CONFIG_IDF_TARGET="esp32s3"`, 240 MHz, 16 MB flash, Octal
  PSRAM 80 MHz (`SPIRAM_USE_MALLOC`, `SPIRAM_BOOT_INIT`), `WIFI_RX_BA_WIN=6` (S3 kuralı),
  mDNS ETH ön tanımı kapalı.
- `firmware/sdkconfig.defaults.esp32s3`: S3'e özel `CONFIG_MBEDTLS_HARDWARE_AES=n`. Bu kartta
  IDF v5.4.1 mbedTLS AES-DMA, WPA EAPOL anahtar çözme sırasında `esp_aes_wait_dma_done()`
  içinde sonsuz döngüye girip task watchdog tetikliyordu (COM9: `CPU 0: wifi`, backtrace
  `wpa_sm_rx_eapol → esp_aes_crypt_ecb → esp_aes_process_dma`); yazılım AES ile STA `corpse`
  ağına bağlandı.
- `firmware/partitions.csv`: 16 MB layout — `nvs` `0x9000`/`0x20000`, `otadata` `0x29000`/`0x2000`,
  `phy_init` `0x2B000`/`0x1000`, `ota_0` `0x30000`/`0x7E0000`, `ota_1` `0x810000`/`0x7E0000`
  (7,86 MiB'lık iki OTA slotu).
- ESP32'ye özgü PSRAM'sız uyumluluk sarmalayıcıları (`wake_model_info.c`, `wake_heap_compat.c`
  ve linker `--wrap=flash_model_info` / `--wrap=heap_caps_aligned_alloc`) yalnız
  `CONFIG_IDF_TARGET_ESP32` altında derlenir; S3'te ESP-SR gerçek 8 MB PSRAM'i kullanır.
- LTO: IDF `esp_system`, `esp_hw_support`, `esp_mm` S3'te `-fno-lto` (IDF `DRAM_CONST_ATTR`
  yamasının `.dram1c` bölüm çakışması); ürün kodu LTO kalır.
- Flash: `erase_flash` + 16 MB layout, bootloader `0x0`, partition table `0x8000`, `otadata`
  `0x29000`, uygulama `0x30000`; dört bölgenin geri okuması SHA-256 birebir doğrulandı.
  Uygulama imajı 1,367,936 B (yazılım AES), OTA slotunun %83'ü boş.
- Cihaz doğrulaması (COM9 / `corpse`): `sta_connected:true`, `ap_active:false`,
  `ip:"192.168.2.117"`, `rssi:-63`, `free_heap≈8.49 MB` (Octal PSRAM heap'te),
  `ota_slot:"ota_0"`, `ota_state:"valid"`, `slot_size:8257536`.
- **TTS akış düzeltmesi (2026-12-30):** Portal TTS isteği bazen 30 sn+ takılıp tüm HTTP'yi
  kilitliyordu; COM9 logunda `TTS-SEND: waited 30530 ms (0 stalls)` görüldü. S3'te Wi-Fi/lwIP
  tamponları iç RAM'e alındı (`SPIRAM_TRY_ALLOCATE_WIFI_LWIP=n`), TX/RX tamponları ve TCP
  pencereleri büyütüldü (`STATIC_RX=6`, `DYNAMIC_RX=32`, `DYNAMIC_TX=32`, `BA_WIN=12`,
  `TCP_SND_BUF=32768`, `TCP_WND=32768`). 154.668 B TTS WAV artık 12/12 istekte 0,9–4,6 sn'de
  tamamlandı.
- **Tanılama:** `uart_bridge.c` S3'te ürün loglarını USB-Serial/JTAG'e (COM9) de aynalar; UART0
  köprüsü 1.5 M'de ayrıca çalışmaya devam eder.
- **Manuel oynatma "memory" düzeltmesi (2026-12-30):** `/api/tts-test/play` bazen
  `503 {"error":"memory"}` dönüyordu. COM9 kanıtı: `TTS-PLAY-ALLOC: rx=1 decode=1 ring=0 cap=0
  done=1 stream=1 internal_free=157235 internal_largest=8257536 total=94764`. Kök neden:
  `xStreamBufferCreate()` FreeRTOS `pvPortMalloc()` kullanır; bu da ESP-IDF'de yalnız iç RAM
  (`MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT`) verir. Wi-Fi/TLS/STT sonrası iç RAM'in en büyük bloğu
  32 KiB'ın altına düşünce ring hiç ayrılamıyordu (PSRAM'de 8 MB boş olmasına rağmen). Ring artık
  `heap_caps_malloc(MALLOC_CAP_SPIRAM)` (yedek: iç RAM) + `xStreamBufferCreateStatic` ile
  ayrılıyor; `TTS-PLAY-ALLOC` ring boyutu, PSRAM kullanımı ve heap durumunu loglar. Arka arkaya
  12/12 `/api/tts-test` + `/api/tts-test/play` isteği 200 döndü (`ring=98304 psram=1`).
- **Hoparlör tanılaması (2026-12-30):** `/api/tts-test/play` 200 dönerken COM9'da
  `TTS-PLAY: ms=2563 dma_ovf=0 dma_active=0 result=0 dma_blocks=257 pcm_blocks=254
  pad_high=7 pad_low=7 amp_high=1 amp_low=0` görüldü. Yani yazılım 32-bit stereo 48 kHz çerçeveleri
  TX DMA'ya yazıyor (`pcm_blocks=254` sıfır olmayan blok), BCLK/LRCLK/DOUT pad'lerinde hem yüksek
  hem düşük seviye ölçülüyor (mask bitleri 2^0=BCLK, 2^1=LRCLK, 2^2=DOUT; 7=üçü de) ve AMP_ENABLE
  (GPIO21) oynatma boyunca yüksek kalıyor. Bu pad gözlemleri elektriksel ölçüm veya akustik kanıt
  değildir.
- **5V besleme kök nedeni (2026-12-30, operatör ölçümü):** DevKitC'nin USB-C soketinden 5V/MCU
  pinine gelen gerilim yalnız ~4,6 V'tur (USB VBUS'a seri diyot düşümü). Voice HAT V1 bu ~4,6 V
  ile beslenince 5V rayı ~0,45 V'a çöküyor (operatör ölçümü; enerjisiz 5V-GND direnci 40 MΩ'dan
  düşerek kısa devre göstermiyor, GND sürekliliği ve pin 2/6 kablolaması doğru). Aynı HAT
  **doğrudan 4,98 V** ile beslenince ray sabit ~4,9 V'ta kalıyor ve çökmüyor. Yani HAT arızalı
  değil; DevKitC'nin diyotlu USB 5V passthrough'u yetersiz. Çözüm: HAT 5V rayı **harici regüle
  5V (≥2,5–3 A)** kaynaktan beslenmeli (HAT pin 2 + GND pin 6), S3 ayrı USB'den çalışmalı,
  GND'ler ortak bağlanmalı ve iki 5V kaynağı aynı raya paralel verilmemeli. Bu, `YKV-HW-005`
  gereksinimiyle (regüle 5V ≥3 A) uyumludur. **Dikkat:** HAT'e harici 5V verilirken S3'ün J1-21
  (5V) pini HAT pin 2'den ayrılmalıdır; iki kaynak aynı raya paralel bağlanmamalıdır.
- **Açık:** Harici 5V ile Voice HAT hoparlör akustik doğrulaması, WakeNet `Hi, Jason` ve
  STT/LLM/TTS fiziksel turu; bunlar aşağıdaki doğrulama listesinde open maddelerdir.

## 3.1 USB-C soketleri

- **"USB" soketi:** yerel USB-Serial/JTAG (GPIO19/20). Flash ve ROM/acil mesajları buradan
  gelir (`esptool --port COMx`, `VID 303A:1001`). Kart ROM indirme modundayken port numarası
  değişebilir (bu koşuda COM8 → COM9).
- **"UART" soketi:** USB-UART köprüsü (GPIO43/44). Uygulama logları `uart_bridge_init()` ile
  UART0'a **1.500.000 baud**'a yönlendirilir; uygulama loglarını (IP, heap, WakeNet) görmek için
  bu köprü COM portu 1.5 M'de dinlenir. Boot ROM mesajları 115200 baud'dadır.

## 4. Doğrulama listesi

- [x] Kart üzerindeki silkscreen ile J1/J3 pin numaraları doğrulandı (v1.1 belgesiyle).
- [x] 16 MB flash/flash boyutu, 8 MB Octal PSRAM ve OTA slotu `esptool`/`/api/ota/status` ile doğrulandı.
- [x] Firmware flashlandı (COM9 USB-Serial/JTAG), geri okuma SHA-256 eşleşti.
- [x] `corpse` STA bağlantısı ve portal API yanıtı (`sta_connected:true`, `free_heap≈8.49 MB`).
- [ ] Güç kapalıyken tüm kablolar kontrol edildi; 5V-GND ve 3V3-GND kısa devresi yok.
- [ ] `SPKR_L-` GND'ye bağlı değil; hoparlör BTL çıkışlarına ayrı bağlandı.
- [ ] I2S BCLK/LRCLK/DOUT/DIN ve AMP_ENABLE pinleri yukarıdaki tabloyla uyumlu.
- [ ] İlk açılışta seri log alınabiliyor ve AMP_ENABLE boot sırasında düşük kalıyor.
- [ ] WakeNet modeli ve STT/LLM/TTS turu S3 üzerinde fiziksel olarak test edildi (ayrı kabul).
