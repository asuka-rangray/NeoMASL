# NeoMASL の外部依存関係と参考資料

NeoMASL の [MIT ライセンス](LICENSE) は、以下の外部ソフトウェア、参考資料、再生する作品データには適用されません。これらはソース配布物に含めていません。

## 書庫の読み込み

NeoMASL は書庫を開く際に、利用者が用意した x64 版 [7-Zip](https://www.7-zip.org/) の 7z.dll を動的に読み込みます。7-Zip の作者は Igor Pavlov 氏です。DLL を別途配布する場合は、配布するバージョンに付属するライセンスと [7-Zip のライセンス情報](https://www.7-zip.org/license.txt) を確認してください。

## 互換性の参考にしたソフトウェアと資料

- M-MASL（KUNI-soft / TDU）、M-WinMASL（shimarin）
- [MASL データ開発キット](https://www.vector.co.jp/soft/dos/art/se019306.html) — MSL の命令仕様
- [M-MASL 開発セット](https://www.vector.co.jp/soft/dos/art/se029040.html) — MMS の命令仕様と NAK 形式。互換方式の詳細は [MMS の仕様](MMS.md) を参照してください。
- [How DIET compression works](https://entropymine.wordpress.com/2023/08/15/how-diet-compression-works/) — DIET 圧縮形式
- [ISH 1.11](https://cdn.netbsd.org/pub/pkgsrc/distfiles/ish-1.11.tar.gz) — ISH の符号化形式
