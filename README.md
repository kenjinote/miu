# miu — 次世代テキストエディタ
miuをフォークしてWindows版をAppContainerでよりセキュアに利用できるようにしたものです。
## ビルド手順 🔧

本プロジェクトは文字コード判定に Google `compact_enc_det` を使用しています（ソースコードおよびビルド済みライブラリはリポジトリ内に同梱されています）。

### 1. ビルド

`lib/ced.lib` および `include/compact_enc_det/` が同梱されているため、そのまま Visual Studio または MSBuild でビルドできます。

```powershell
msbuild miu.sln /p:Configuration=Release /p:Platform=x64
```

#### Win32 App Isolation MSIX（x64）

Windows 11 バージョン 24H2 以降では、Win32 App Isolation（`appSilo`）で動作する MSIX を作成できます。ファイルを開く・保存する際は Windows のファイルピッカーを使い、選択したファイルへのアクセスを `FutureAccessList` に保持します。Explorer からのドラッグ＆ドロップでは、Windows が許可したファイルを直接開きます。元のファイルに保存する権限がない場合は保存先を選びます。最近使ったファイルの履歴は、このパッケージのアプリデータに保存されます。

この MSIX は `runFullTrust` を要求せず、対応 OS では AppContainer / Low IL で起動します。appSilo 非対応の OS 向けの旧形式エントリーポイントも Partial Trust の AppContainer に指定しています。

Visual Studio の C++ ビルドツールと Windows SDK、[WinApp CLI](https://github.com/microsoft/WinAppCli) を用意してから、次のようにビルドします。

```powershell
# 開発用の自己署名証明書を生成する場合
New-Item -ItemType Directory -Force out | Out-Null
winapp cert generate --manifest .\package\PartialTrust.appxmanifest --output .\out\miu-partial-trust.pfx --export-cer
.\scripts\build_partial_msix.ps1 -Certificate .\out\miu-partial-trust.pfx
Import-Certificate -FilePath .\out\miu-partial-trust.cer -CertStoreLocation Cert:\LocalMachine\TrustedPeople # この行だけ要admin
Add-AppxPackage .\out\miu-partial-trust-x64.msix # CLIでインストールの場合
# .\outをエクスプローラーで開いてmiu-partial-trust-x64.msixをダブルクリックするか
# Invoke-Item .\out\miu-partial-trust-x64.msix
# でMSIX GUIインストーラーの画面が開く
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
