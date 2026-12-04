# Hazır LineageOS 24.0 GSI / SM-A750F incelemesi

Güncelleme: 2026-12-04. Hedef SM-A750F, a7y18lte, Exynos 7885, 4 GB RAM.
Bu inceleme mevcut çalışan Android 11 portunu yeniden kullanarak tam Android
kaynak derlemesini önleme yolunu değerlendirir. Telefona erişilmedi.

## İncelenen imajlar

Kaynak [eyzner/LineageOS-GSI](https://github.com/eyzner/LineageOS-GSI/releases).
Geliştirici bu imajları gayriresmî genel sistem imajı olarak yayımlıyor.
Yayın deposundaki etiket ağacında README, sürüm notları ve ekran görüntüleri
var; dondurulmuş build manifesti/patch seti yok. Sürüm özellikleri binary
incelemesidir; yeniden üretilebilir derleme veya geliştirici güven incelemesi
tamamlanmadı.

| Aday | Sıkıştırılmış bayt | Açılmış bayt | Doğrulanan dosya sistemi | Sonuç |
| --- | ---: | ---: | --- | --- |
| [20261104 Vanilla](https://github.com/eyzner/LineageOS-GSI/releases/tag/lineage-24.0-20261104), `LINEAGEOS24-VANILLA-EROFS.img.xz` | 1.103.247.616 | 1.739.550.720 | EROFS, magic `e2e1f5e0` @1024 | Mevcut A7 kernel/fstab ile doğrudan bağlanamaz |
| [20261029 Vanilla](https://github.com/eyzner/LineageOS-GSI/releases/tag/lineage-24.0-20261029), `lineage-24.0-20261029-UNOFFICIAL-arm64_bvN.img.xz` | 940.306.300 | 2.400.296.960 | ext4, debugfs ile okunabildi | Dosya sistemi bakımından daha uygun analiz adayı; boot doğrulanmadı |

İlk aday yalnızca 66.100 bayt HTTP range verisiyle incelendi. XZ header,
footer ve index CRC'leri doğrulandı, 70 bloktaki açılmış boyut toplandı ve ilk
4096 çıktı baytı okundu. Arşivin tamamı ve SHA-256'sı doğrulanmadı. İkinci
adayın ilk incelemesi 66.324 bayt kullandı ve ext ailesi imzasını doğruladı.
Ardından ikinci adayın tamamı indirilerek stream halinde açıldı; sıkıştırılmış
arşiv ayrıca diskte tutulmadı.

**29 Ekim arşivi için SHA-256 doğrulandı:**
`e6096462437491afcd309638a7ff42ab4ff2255396f1bf225af0783b6f0ad703`.

**Açılmış imaj SHA-256:**
`b200c87fa58aaa24bb1299b0e3c624a0a7421d9b86872f2476722f95f67c9df0`.

Yerel analiz dosyası `/workspace/scratch/a7-gsi-20261029.ext4`.
Bu dosya A7 için hazırlanmış/boot-test edilmiş flash paketi değildir.

## İmajın içinden doğrulanan bilgiler

`/system/build.prop` içinde `ro.build.version.release=17`,
`ro.build.version.sdk=37`, `ro.build.version.sdk_full=37.0`,
`ro.lineage.device=tdgsi_arm64_ab` ve güvenlik yaması `2026-10-01` mevcut.
CPU listesi `arm64-v8a,armeabi-v7a,armeabi`; eski 32 bit vendor ile ABI
uyumu henüz doğrulanmış değil.

`/system/apex/com.android.tethering.capex` içindeki `original_apex`, ardından
`apex_payload.img` yerelde açıldı. `/bin/netbpfload` Android 37 için ARM64
ELF. SHA-256:
`826016e6a73d1d55f5185e56d5eb79c13d6c1283a790838a6d6d566495dcc18e`.
Binary stringlerinde `Android 25Q4 requires kernel 5.10.` ve diğer eski/new
kernel eşikleri var. `/etc/netbpfload.35rc`, bu programı `bpfloader` servisi
olarak başlatıyor ve `reboot_on_failure reboot,bpfloader-failed` içeriyor.
String varlığı tek başına kontrol akışını kanıtlamaz; binary çalıştırılmadı.
Bu bulgu [önceden incelenen LineageOS 24 kernel kontrolüyle](android17-netbpf-kernel-gate.md)
tutarlı. Bu adayın 4.4 kernel desteği sağladığı doğrulanmadı.

İmajın `/system/etc/vintf/` dizini framework matrislerini `7`, `8`,
`202404`, `202504`, `202604` ve `device` olarak içeriyor. FCM3 matrisi
bulunmadı. Çalışan Ekim A7 vendor imajı önceki incelemede FCM3 / SDK30
bildiriyordu. Birleştirilmiş `checkvintf` çalıştırılmadı; düzey numarasını
değiştirmek eksik HAL uyumunu çözmez.

## Çalışan A7 referansının yeniden kullanımı

- Mevcut yerel 17 Ekim boot imajının kernel config'i
  `CONFIG_EXT4_FS=y`, `CONFIG_IKCONFIG=y` ve devre dışı BPF syscall içeriyor.
  `CONFIG_EROFS_FS` seçeneği bulunmuyor. Kernel sürümü önceki incelemede
  `4.4.302-g6020dfa83151` olarak doğrulanmıştı. Aynı config yeniden
  çıkarılmadı.
- Boot ramdiskinin gzip/newc arşivinden `fstab.exynos7885` okundu. `system`,
  `system_ext`, `product`, `vendor`, `odm` ext4 ve
  `wait,logical,first_stage_mount` kullanıyor. Bu doğrudan yayımlanmış boot
  içeriği; dosya adına bakarak farklı cihaza ait fstab seçilmedi.
- Pinned `device_samsung_a7y18lte@f17643b` BoardConfig retrofit dynamic
  partitions tanımlıyor. SYSTEM fiziksel alanı 4.093.640.704 bayt, paylaşılan
  dynamic group 4.878.169.856 bayt. 2.400.296.960 baytlık GSI tek başına bu
  sayılardan küçük. Gerçek logical partition tahsisi, diğer partitionlar ve
  metadata bilinmeden telefona sığdığı söylenemez. Başka kaynakta görülen
  3.833.593.856 baytlık sabit system varsayımı bu portun layout'u değildir.
- Modern deneysel 6.15 Image'ın mevcut config'i de EROFS'u kapalı tutuyor.
  Ext4 adayını seçmek bu dosya sistemi farkını önler; modern A7 güç/depolama
  ve boot DTS eksiklerini çözmez.

Bu nedenle hazır GSI ile tam Android derlemesi ertelenebilir. İlk format
engeli ext4 adayla aşılmıştır. Çalışan 4.4 kernel ile Android 17 BPF/boot
uyumu ve FCM3 vendor uyumu esas çözülmemiş bağımlılıklardır. İmajın tümünü
yeniden derlemek bu bağımlılıkları kendiliğinden çözmez.

## Tekrar üretim ve devam noktası

`tools/inspect_remote_gsi.py` tam indirmeye dönüşen range isteklerini reddeder,
XZ index boyutunu sınırlar ve sparse dosyalarda açılmış XZ boyutunu gerçek
block-device boyutundan ayırır. Sonuçtaki `android_version_verified=false`
yalnızca bu küçük range incelemesinin sınırıdır; yukarıdaki Android 17 bilgisi
ayrı tam ext4 incelemesinden gelir.

```sh
python3 tools/inspect_remote_gsi.py \
  https://github.com/eyzner/LineageOS-GSI/releases/download/lineage-24.0-20261029/lineage-24.0-20261029-UNOFFICIAL-arm64_bvN.img.xz \
  --archive-bytes 940306300
python3 -m unittest tests.test_remote_gsi -v
# Yerelde açılmış aynı imaj varsa yeniden indirmeden:
debugfs -R 'cat /system/build.prop' /workspace/scratch/a7-gsi-20261029.ext4
debugfs -R 'ls -l /system/etc/vintf' /workspace/scratch/a7-gsi-20261029.ext4
```

Başlangıçta boş alan 3,50 GiB üstündeydi; indirme/açma öncesinde açılmış
imaj + 512 MiB pay kontrol edildi. CPU zaman sınırı `unlimited` idi; indirme
240 saniyelik timeout ile 51 saniyede tamamlandı. Sonrasında yaklaşık 1,3 GiB
boş alan kaldı. 400 GiB/64 GiB kaynak derleme bütçesi bu yöntemin gereği değil.

Testler: 6 yeni yapısal/hata durum testi ve toplam 345 Python testi geçti.
Mevcut `m4`/`secilc` araçları `/workspace/scratch/a7-tools/usr/bin` ve kendi
library diziniyle kullanıldı; paketler tekrar indirilmedi.

Sonraki odak, bu checksum'lı ext4 adayın BPF programı ile çalışan A7 kernel
arasındaki gerçek farkları ve FCM3 HAL ihtiyaçlarını kaynak/binary seviyesinde
eşlemek. Kernel sürümünü taklit etmek, reboot/SELinux/VINTF denetimlerini
kapatmak bir çözüm olarak uygulanmayacak. Daha önceki 6.15 board/ACPM
çalışmaları korunuyor. Telefonda boot ve tüm donanım özellikleri **Not tested**.
Flash işlemi için henüz cihaz testi talebi yok.
