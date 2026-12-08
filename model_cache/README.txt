Taruh file model 0.3.DL di folder ini: *.dff dan *.txd.
Nama boleh 0x-prefixed (copy langsung dari SAMP\cache PC) atau XXXXXXXX.
CRC32 isi file harus sama dengan nama file — script menolak file yang tidak cocok.

Build ulang zip + manifest:
  powershell -ExecutionPolicy Bypass -File tools\build-model-cache.ps1

Hasil: dist\SearchRP_ModelCache.zip + dist\cache_manifest.json
Setelah itu upload dua file itu ke release cache-v1, lalu update manifest_mobile.json.
