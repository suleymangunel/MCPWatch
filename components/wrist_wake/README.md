# wrist_wake

`wrist_wake`, QMI8658 hareket sensörlü ESP32-S3 saatleri için bir ESP-IDF bileşenidir. Saati **derin uykuya** sokar ve **bileği kaldırınca** uyandırır.
İlk olarak Waveshare ESP32-S3-Touch-AMOLED-2.06 üzerinde, saat bileğe takılıyken ölçülen verilerle ayarlandı (18.11.2026).

## Akış

```
ekran açık ──(uygulama wrist_wake_sleep() çağırır)──► derin uyku
                                                       │  QMI8658 "wake-on-motion" kurulu
                                                       │  (bileği kaldırma eşiği 80 mg)
hareket eşiği aşıldı ◄─────────────────────────────────┘
   │
   ▼
ESP açılır, ekran KAPALI kalır, ivmeölçer ~2,5 sn izlenir
   ├─ hareket tutarsa  → wrist_wake_start() döner, uygulama ekranı açar
   └─ tutmazsa         → doğrudan derin uykuya döner (uygulama kodu hiç çalışmaz)

BOOT tuşu / zamanlayıcı / ilk açılış → wrist_wake_start() her zaman döner
```

## Kullanım

Bileşen projenin `components/wrist_wake` klasöründe durur; ESP-IDF onu kendiliğinden bulur,
`idf_component.yml`'e satır eklemek gerekmez. Başka bir projede kullanmak için klasörü o projenin
`components/` klasörüne kopyalayın ya da `path:` ile gösterin:
```yaml
dependencies:
  wrist_wake:
    path: ../amoled_saat/components/wrist_wake
```

`app_main()`:
```c
#include "wrist_wake.h"

static void ekrani_kapat(void *ctx) { /* panel uyku, dokunmatik, ses kapat */ }

void app_main(void)
{
    wrist_wake_config_t cfg = WRIST_WAKE_DEFAULT_CONFIG();
    cfg.i2c_bus = bsp_i2c_get_handle();
    cfg.gesture = ayarlardan_okunan_hareket;      // WRIST_GESTURE_RAISE
    cfg.before_sleep = ekrani_kapat;
    wrist_wake_info_t info;
    wrist_wake_start(&cfg, &info);   // reddedilen uyanmada buradan geri dönmez

    /* ekran, arayüz ... */

    if (bos_kalma_suresi > 15000) wrist_wake_sleep();   // geri dönmez
}
```

| Ayar | Varsayılan | Açıklama |
|---|---|---|
| `imu_addr` | `0x6B` | QMI8658 adresi |
| `imu_int_gpio` | `GPIO_NUM_21` | QMI8658 INT1. **RTC pini olmalı (S3'te 0–21).** |
| `button_gpio` | `GPIO_NUM_0` | Aktif-düşük uyandırma tuşu; `GPIO_NUM_NC` = yok |
| `wom_mg_raise` | 80 | Bileği kaldırma modunda uyandırma eşiği (mg) |
| `wom_mg_shake` | 200 | Çift sallama modunda uyandırma eşiği (mg) |
| `timer_wake_s` | 0 | N saniyede bir uyan (0 = kapalı) |
| `dump_samples` | true | Her kontrolden sonra örnekleri USB'ye yaz (USB bağlı değilse yazmaz) |

Ek fonksiyonlar:
- `wrist_wake_face_up()`: Saatin anlık "yüz yukarı" değerini verir. Dümdüz yüzü yukarı +1, yan 0, yüzü aşağı -1.
- `wrist_wake_set_gesture()`: Hareket türünü değiştirir. Kalıcı olarak saklamak uygulamanın işidir.
- `wrist_wake_set_sources(button, motion)`: Derin uykudan hangi kaynakların uyandıracağını seçer (varsayılan: ikisi de). İkisi birden kapatılamaz, tuş açık kalır. Hareket kapalıyken IMU uyku boyunca kapatılır.

Eşiklerin hepsi derleme sırasında değiştirilebilir, örneğin `-DWRIST_RAISE_UP_MIN=0.45f`. Liste `include/wrist_gesture.h` içinde.

## Bileği kaldırma nasıl tanınıyor

Üç koşulun **hepsi** sağlanmalı:
1. **Saat yüzü yukarı bakıyor:** Yerçekiminin ekrana dik bileşeni ≥ 0,50 (en fazla 60° eğik).
2. **Saat sabit:** Son 300 ms boyunca her eksendeki oynama ≤ 0,15 g.
3. **Saat önceden yüzü yukarı değildi:** Uyumadan önceki ya da pencere içindeki en düşük **sakin** değer ≤ 0,45. Bu koşul, masada yüzü yukarı duran saatin vurulunca açılmasını ve klavye başında yazarken ekranın yanmasını engelliyor.

## Ölçümlerden öğrenilenler (kütüphanede hepsi çözüldü)

| Sorun | Ölçüm | Çözüm |
|---|---|---|
| Waveshare `qmi8658_enable_wake_on_motion()` çalışmıyor | Eşiği yazıyor, CTRL9 "WoM ayarını yaz" komutunu göndermiyor | Kayıtçılar doğrudan yazılıyor, CTRL9 el sıkışması yapılıyor |
| Uyku modundan normal moda geçince filtre "çınlıyor" | 560 ms boyunca ±8 g | Uyanınca sensör yazılımla sıfırlanıyor; çınlama 20 ms'ye iniyor |
| Sıfırlamadan sonraki ilk okumalar geçersiz | İlk ~20 ms: her eksende −8 g | 25 ms bekleniyor, 2 örnek atılıyor |
| Masaya vurunca tek örnekte "eğik" okuma | `up` 1,06 → 0,15 (tek örnek) | Yön kararında yalnızca \|a\| ≈ 1 g olan sakin örnekler sayılıyor |
| 48° eğik bakış reddedildi | `up` 0,67 | Eşik 0,70 → 0,50 |
| Geç başlayan kaldırma pencereden taştı | Kaldırma 1,1–1,4 sn'de başladı | Pencere 1,5 → 2,5 sn; reddedilince "en düşük" yön saklanıyor |
| QMI8658 INT1 sabit seviye değil | Her olayda seviye değişiyor | Uyumadan önce pin okunuyor, ters seviyede uyanılıyor |
| Tuşa basmak saati sarsıyor, hareket uyandırması tuştan önce geliyor | BOOT basışları "hareket yok" diye reddedilip kayboldu | Hareket kontrolü sırasında tuş da okunuyor; basılıysa hemen uyanılıyor |
| Uyanma gecikmesi | Önyüklemeden ilk örneğe ~100–130 ms, sensör sıfırlama +~60 ms | `CONFIG_BOOTLOADER_SKIP_VALIDATE_IN_DEEP_SLEEP=y` önerilir |

Ölçülen ivme tepeleri (|a| − 1 g):

| Hareket | En yüksek |
|---|---|
| Bileği kaldırma | 0,3–0,5 g |
| Yürüyüş | 0,71 g'ye kadar |
| Saat bilekteyken masaya vurma | 0,98 g |
| Bilek sallama | 0,6–0,92 g |

## Çift sallama: DENEYSEL

Çift sallama şu an güvenilir değil. İki nedeni var:
- Yürüyüş ve masaya vurma da aynı büyüklükte ivme üretiyor (tabloya bakın), yani yalnızca ivmeye bakarak ayırt edilemiyor.
- Hızlı bir "tık-tık", ESP açılıp örneklemeye başlamadan bitiyor (~0,3 sn).

Ancak "salla, 1 saniye bekle, salla" ritmiyle çalışıyor. Asıl çözüm için planlanan:
- QMI8658 FIFO'su: uyku sırasındaki hareket geçmişi okunur.
- Jiroskop: bilek dönme hızı ayırt edici özellik olur.

## Testler

```bash
test/host/run_tests.sh
```
- **Sentetik senaryolar:** `test/host/gesture_test.c`.
- **Gerçek kayıtlar:** `test/data/*.csv`. Bunlar saatten alınmış, etiketli uyanma kayıtları: bilekte kaldırma, kol indirme, yürüyüş, masaya vurma. Her eşik değişikliğinden sonra bu testleri çalıştırın; gerçek bir davranış bozulursa test başarısız olur.
- **Yeni kayıt eklemek:** `dump_samples=true` iken USB logundaki `S,ms,ax,ay,az` satırlarını bir `.csv` dosyasına koyun. İlk satır `# expect=ACCEPT|REJECT prev_up=<logdaki değer>` olmalı.

## Başka bir karta taşırken
- `imu_int_gpio` bir RTC pini olmalı.
- Sensörün yönünü kontrol edin: saat yüzü yukarı dururken `wrist_wake_face_up()` ≈ +1 dönmeli. Ters çıkarsa `-DWRIST_FACE_UP_SIGN=1.0f` kullanın.
- `before_sleep` içinde ekranı, dokunmatiği ve sesi kapatın. Kütüphane karta özel donanıma dokunmaz.
