# miu — 次世代テキストエディタ
miuをフォークしてWindows版をAppContainerでよりセキュアに利用できるようにしたものです。
## ビルド手順 🔧

本プロジェクトは文字コード判定に Google `compact_enc_det` を使用しています（ソースコードおよびビルド済みライブラリはリポジトリ内に同梱されています）。

### 1. ビルド

`lib/ced.lib` および `include/compact_enc_det/` が同梱されているため、そのまま Visual Studio または MSBuild でビルドできます。

```powershell
msbuild miu.sln /p:Configuration=Release /p:Platform=x64
```

#### partial trust MSIX（x64）

Windows 10 バージョン 2004 以降では、AppContainer で動作する MSIX を作成できます。ファイルを開く・保存する際は Windows のファイルピッカーを使い、選択したファイルへのアクセスを `FutureAccessList` に保持します。最近使ったファイルの履歴は、このパッケージのアプリデータに保存されます。ファイルのドラッグ＆ドロップはAppContainer化での実装が困難なためこの機能は削除されました。

Visual Studio の C++ ビルドツールと Windows SDK、[WinApp CLI](https://github.com/microsoft/WinAppCli) を用意してから、次のようにビルドします。

```powershell
# 開発用の自己署名証明書を生成する場合
New-Item -ItemType Directory -Force out | Out-Null
winapp cert generate --manifest .\package\PartialTrust.appxmanifest --output .\out\miu-test.pfx --export-cer
.\scripts\build_partial_msix.ps1 -Certificate .\out\miu-test.pfx
```

出力先は `out\miu-partial-trust-x64.msix` です。これは Microsoft Store 版とは別のパッケージ ID です。自己署名の証明書は開発・検証用で、インストール先で公開証明書を信頼する必要があります。例えば管理者の PowerShell で、生成した `.cer` をコンピューターの「信頼された人」ストアに登録してから、MSIX をインストールできます。

```powershell
Import-Certificate -FilePath .\out\miu-test.cer -CertStoreLocation Cert:\LocalMachine\TrustedPeople
Add-AppxPackage .\out\miu-partial-trust-x64.msix
```

配布時は信頼された証明書で署名し、その Publisher をマニフェストの `Identity.Publisher` と一致させてください。証明書を指定しなければ未署名パッケージが生成されます。`.pfx` には秘密鍵が含まれるため配布しないでください。

<details>
<summary><code>ced.lib</code> をソースから再ビルドする場合</summary>

```powershell
git clone https://github.com/google/compact_enc_det.git
cd compact_enc_det
cmake . -G "Visual Studio 18 2026" -A x64
cmake --build . --config Release
```
生成された `ced.lib` を `lib/` ディレクトリに配置してください。
</details>
