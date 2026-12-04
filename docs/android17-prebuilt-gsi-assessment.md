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

## Devam kaydı: ilk BPF hatası ve imaj içi kaynak manifesti

Aynı oturumun devamında imaj tekrar indirilmeden ELF incelendi.
`.gnu_debugdata` içindeki sıkıştırılmış sembol tablosu `main` fonksiyonunu
`0x9ce0`, global başlatıcıyı `0x11920` olarak tanımlıyor. `doLoad`, `main`
içine inline edilmiş. İlk kernel denetiminde:

| ELF sanal adresi | İşlem | Etkisi |
| --- | --- | --- |
| `0xa118` | `ldr w22, [x8, #232]` | Önceden başlatılmış kernelVer değerini okur |
| `0xa11c` | `lsr w8, w22, #16` | Major/minor alanını ayırır |
| `0xa120` | `cmp w8, #0x408` | En fazla 4.8.x karşılaştırması |
| `0xa124` | `b.ls 0xa268` | 4.9 öncesi sürümde hata koluna gider |
| `0xa270..0xa27c` | `x2=0x24e0`, log çağrısı | `Android S & T require kernel 4.9.` mesajı |
| `0xa280` | `mov w0, #3` | Normal fonksiyon dönüşünde hata kodu 3 |

A7'nin `4.4.302` sürümünün kodlanmış değeri `0x0404012e`; 16 bit sağa
kaydırılınca `0x404 <= 0x408` olduğundan hata kolu seçilir. Bu, telefon
üzerinde çalıştırılmış bir test değil, checksum'lı ELF kontrol akışının statik
analizidir. Daha erken init/APEX hatası yoksa normal ilk loader çağrısı için
beklenen ilk kernel hatası budur. Android 17'nin sonraki 5.10 kontrolüne
ulaşılması bile gerekmez. `.35rc` reboot kuralına ek olarak sistemdeki
`netbpfload.rc`, `exec_start bpfloader` ardından
`wait_for_prop bpf.progs_loaded 1` çalıştırıyor; bundan sonra netd başlatılıyor.

Global başlatıcı `uname()` okuyor; ayrıca `ro.bpf.kver_override` property
yolunu içeriyor. İncelenen sistem init dosyalarında ve system/product/
system_ext build property dosyalarında bu property için bir atama bulunmadı.
Tüm runtime property kaynaklarının yokluğu kanıtlanmış değil. Bu property'yi
eklemek, loaded işaretini taklit etmek veya reboot kuralını silmek çözüm
olarak uygulanmadı. Mevcut A7 config'inde `CONFIG_BPF_SYSCALL=n`,
`CONFIG_BPF_JIT=n`, `CONFIG_NET_CLS_BPF=n`, `CONFIG_NET_ACT_BPF=n`; kernel
sürüm denetimi geçse bile gerçek BPF uygulaması gerekir. Mevcut depoda syscall
açma kaynak patch'i ve derlenmiş kernel deneyi zaten var; tekrar yapılmadı.

İmajın içinde ayrıca `/system/product/etc/build-manifest.xml` bulundu.
Yayın deposunda manifest yoktu; **binary içinde gömülü, 1247 proje içeren
manifest var**. İlgili kamu kaynaklarının bildirdiği revision'lar:

| Yol | Repository | Revision |
| --- | --- | --- |
| `build/make` | `LineageOS/android_build` | `90d006387398ae6899145e6531a304500cfa0f70` |
| `packages/modules/Connectivity` | `LineageOS/android_packages_modules_Connectivity` | `7c04d866538e6f689823b769fb5c1e614ca0e295` |
| `system/bpf` | `LineageOS/android_system_bpf` | `1787201ef62581ee5532fdb1e5b0cbc3fb137dab` |
| `system/netd` | `LineageOS/android_system_netd` | `fb7e47052620fd1139522e2b3d1343c8680f7c0f` |
| `device/phh/treble` | `cawilliamson/android_device_phh_treble` | `ad694645eb591f00b3acced10b546397812435ec` |

Connectivity revision'u depoda daha önce incelenen Android 17 pin'iyle aynı.
Bu yüzden kaynak eşikleriyle ELF bulguları aynı referansa bağlanabiliyor.
Manifest, derleyicinin yerel patch/dirty durumunu belgelemiyor; her byte'ın
değiştirilmemiş upstream kaynaktan geldiği iddia edilmiyor.

Yeni kontrol, farklı binary SHA-256'sında tahmin yürütmek yerine hata verir:

```sh
python3 tools/check_gsi_bpf_gate.py \
  --netbpfload /workspace/scratch/a7-gsi-netbpfload \
  --kernel-makefile tests/fixtures/upstream/kernel/Makefile \
  --kernel-config /workspace/scratch/a7y18lte-20261017-kernel.config
```

Bu komut `blocked=true`, `first_kernel_gate_pass=false`,
`CONFIG_BPF_SYSCALL=n` ve **araç çıkışı 1** verir. Yukarıdaki loader hata
kodu 3, araç çıkışından ayrı bir sonuçtur. 5 yeni regression testi, syscall
açmanın eski sürümü geçirmediğini ve ilk eşik geçişinin Android 17 uyumu
olarak raporlanmadığını denetler.

Bir sonraki bağımlılık, sürüm denetimi korunarak çalışan bir A7 kernel/BPF
uygulamasıdır. Hazır GSI'yi yeniden paketlemek bu somut kernel eksikliğini
gidermez. Güç/depolama driverları ve DTB henüz tamamlanmadığı için önceki
6.15 Image bir telefon testine hazır sayılmıyor.

Sonraki kernel çalışması: [mailbox kaynak ayrımı ve kanal başlatma
checkpoint'i](a7-mailbox-resource-integration.md). Kaynak doğrulaması
eklendi ve gerçek AArch64 driver nesnesi yeniden derlendi; genel GS101
protokolünün A7 sabit-kanal modeliyle uyuşmadığı sonraki engel kaydedildi.
