#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Render 1:1 4K Retina (@2x) iOS App Store Connect "Header and Search Results" creative assets
(Proposal A: Frosted Silk Showcase) across all 28+ languages (34 App Store Connect locales)
and synchronize them to App Store Connect via the App Asset Library API:
  - Product Page Header (PRODUCT_PAGE_HEADER_ASSET):
      3840 x 1646 px (21:9), 24-bit RGB PNG (no alpha), Safe Area: 1646 x 661 at (1097, 493)
  - Search Results (APP_STORE_SEARCH_RESULTS_ASSET):
      3840 x 2560 px (3:2),  24-bit RGB PNG (no alpha), Safe Area: 2168 x 1030 at (836, 765)
"""

from __future__ import annotations

import argparse
import base64
import hashlib
import io
import json
import os
import re
import subprocess
import sys
import tempfile
import time
import urllib.request
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path
from PIL import Image

REPO_ROOT = Path(__file__).resolve().parent.parent
SCRIPTS_DIR = REPO_ROOT / "scripts"
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

import store_minimal_i18n as smi  # noqa: E402
import store_minimal_renderer as smr  # noqa: E402
import appstore_screenshots_sync as ass  # noqa: E402

BASE_URL = "https://api.appstoreconnect.apple.com/v1"

# ============================================================================
# Native Localized Copy Deck for Proposal A (All 31 Languages -> 34 ASC Locales)
# ============================================================================
# Structure per prefix:
#   hdr_l1, hdr_l2_grad : 2-line Product Page Header headline
#   hdr_sub1, hdr_sub2  : 2-line Product Page Header subtitle
#   srch_p1, srch_p2_grad : 1-line Search Results headline (plain + gradient emphasis)
#   pills               : (pill1_memo, pill2_mermaid_math, pill3_code_offline)
#   mm_nodes            : (client, gateway, app_server, fast_cache)
#   mm_badge            : right label on architecture.md titlebar
#   code_comment        : comment in dark TypeScript wing
#   code_b1, code_b2    : 2 bullets in dark TypeScript wing footer

CREATIVE_LOCALE_COPY: dict[str, dict] = {
    "ja": {
        "hdr_l1": "書く時間を、",
        "hdr_l2": "もっと軽やかに。",
        "hdr_sub1": "日々のメモから図表・数式・コードまで。",
        "hdr_sub2": "開いた瞬間にすぐ書ける心地よいエディタ。",
        "srch_p1": "書く時間を、",
        "srch_p2": "もっと軽やかに。",
        "pills": ("シンプル快適メモ", "Mermaid図表・数式", "65言語・広告なし・完全オフライン"),
        "mm_nodes": ("クライアント", "API Gateway", "アプリサーバー", "高速キャッシュ"),
        "mm_badge": "Mermaid 図表",
        "code_comment": "// 65言語＆マルチカーソル編集",
        "code_b1": "・高速起動＆低メモリ設計",
        "code_b2": "・外部キーボードショートカット対応",
    },
    "en": {
        "hdr_l1": "Make Writing",
        "hdr_l2": "Feel Effortless.",
        "hdr_sub1": "From quick daily notes to diagrams, math & code.",
        "hdr_sub2": "Open and start writing right away—100% offline.",
        "srch_p1": "Make Writing ",
        "srch_p2": "Feel Effortless.",
        "pills": ("Simple Daily Notes", "Live Mermaid & LaTeX", "65 Languages · No Ads · Offline"),
        "mm_nodes": ("Client", "API Gateway", "App Server", "Fast Cache"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// 65 languages & multi-cursor",
        "code_b1": "• Instant startup & low memory",
        "code_b2": "• Hardware keyboard shortcuts",
    },
    "zh_cn": {
        "hdr_l1": "让书写时光，",
        "hdr_l2": "更加轻盈自在。",
        "hdr_sub1": "从日常随手记到图表、公式与代码。",
        "hdr_sub2": "即开即写，清爽护眼的轻量编辑器。",
        "srch_p1": "让书写时光，",
        "srch_p2": "更加轻盈自在。",
        "pills": ("清爽舒适便签", "Mermaid图表·公式", "65种语言·无广告·完全离线"),
        "mm_nodes": ("客户端", "API Gateway", "应用服务器", "高速缓存"),
        "mm_badge": "Mermaid 图表",
        "code_comment": "// 65种语言高亮与多光标编辑",
        "code_b1": "・毫秒级启动与低内存占用",
        "code_b2": "・完整支持外接键盘快捷键",
    },
    "zh_tw": {
        "hdr_l1": "讓書寫時光，",
        "hdr_l2": "更加輕盈自在。",
        "hdr_sub1": "從日常隨手記到圖表、公式與程式碼。",
        "hdr_sub2": "打開即寫，清爽護眼的輕量編輯器。",
        "srch_p1": "讓書寫時光，",
        "srch_p2": "更加輕盈自在。",
        "pills": ("簡潔舒適筆記", "Mermaid圖表·公式", "65種語言·無廣告·完全離線"),
        "mm_nodes": ("用戶端", "API Gateway", "應用伺服器", "高速快取"),
        "mm_badge": "Mermaid 圖表",
        "code_comment": "// 65種語法突顯與多游標編輯",
        "code_b1": "・瞬間啟動與低記憶體設計",
        "code_b2": "・支援外接鍵盤快捷鍵操作",
    },
    "ko": {
        "hdr_l1": "글 쓰는 시간을,",
        "hdr_l2": "더 가볍고 쾌적하게.",
        "hdr_sub1": "일상 메모부터 다이어그램·수식·코드까지.",
        "hdr_sub2": "여는 순간 바로 쓰는 기분 좋은 에디터.",
        "srch_p1": "글 쓰는 시간을, ",
        "srch_p2": "더 가볍고 쾌적하게.",
        "pills": ("심플 쾌적 메모", "Mermaid 도표·수식", "65개 언어·광고 없음·오프라인"),
        "mm_nodes": ("클라이언트", "API Gateway", "앱 서버", "고속 캐시"),
        "mm_badge": "Mermaid 도표",
        "code_comment": "// 65개 언어 & 다중 커서 편집",
        "code_b1": "・즉시 실행 & 가벼운 메모리 설계",
        "code_b2": "・외장 키보드 단축키 완벽 지원",
    },
    "de": {
        "hdr_l1": "Schreiben —",
        "hdr_l2": "leicht & entspannt.",
        "hdr_sub1": "Von schnellen Notizen bis Diagramm, Formel & Code.",
        "hdr_sub2": "Sofort startklar, werbefrei und 100 % offline.",
        "srch_p1": "Schreiben — ",
        "srch_p2": "leicht & entspannt.",
        "pills": ("Schlichte Notizen", "Mermaid & LaTeX live", "65 Sprachen · Werbefrei · Offline"),
        "mm_nodes": ("Client", "API Gateway", "App-Server", "Schnell-Cache"),
        "mm_badge": "Mermaid-SVG",
        "code_comment": "// 65 Sprachen & Multi-Cursor",
        "code_b1": "• Sofortstart & extrem leicht",
        "code_b2": "• Tastaturkürzel für iPad & Mac",
    },
    "fr": {
        "hdr_l1": "Écrire devient",
        "hdr_l2": "léger et fluide.",
        "hdr_sub1": "Des notes du quotidien aux schémas, formules et code.",
        "hdr_sub2": "Prêt dès l’ouverture, sans pub et 100 % hors ligne.",
        "srch_p1": "Écrire devient ",
        "srch_p2": "léger et fluide.",
        "pills": ("Notes simples & fluides", "Mermaid & LaTeX live", "65 langages · Sans pub · Hors ligne"),
        "mm_nodes": ("Client", "API Gateway", "Serveur App", "Cache rapide"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// 65 langages & multi-curseurs",
        "code_b1": "• Ouverture instantanée & léger",
        "code_b2": "• Raccourcis clavier matériel",
    },
    "es": {
        "hdr_l1": "Escribir nunca fue",
        "hdr_l2": "tan ligero y cómodo.",
        "hdr_sub1": "De notas diarias a diagramas, fórmulas y código.",
        "hdr_sub2": "Abre y escribe al instante, sin anuncios y offline.",
        "srch_p1": "Escribir nunca fue ",
        "srch_p2": "tan ligero y cómodo.",
        "pills": ("Notas simples y ágiles", "Mermaid y LaTeX en vivo", "65 lenguajes · Sin anuncios · Offline"),
        "mm_nodes": ("Cliente", "API Gateway", "Servidor App", "Caché rápida"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// 65 lenguajes y multicursor",
        "code_b1": "• Inicio instantáneo y ligero",
        "code_b2": "• Atajos de teclado externo",
    },
    "pt_br": {
        "hdr_l1": "Escrever ficou",
        "hdr_l2": "muito mais leve.",
        "hdr_sub1": "De notas rápidas a diagramas, fórmulas e código.",
        "hdr_sub2": "Abra e escreva na hora — sem anúncios e offline.",
        "srch_p1": "Escrever ficou ",
        "srch_p2": "muito mais leve.",
        "pills": ("Notas simples e leves", "Mermaid e LaTeX ao vivo", "65 linguagens · Sem anúncios · Offline"),
        "mm_nodes": ("Cliente", "API Gateway", "Servidor App", "Cache rápido"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// 65 linguagens e multicursor",
        "code_b1": "• Abertura instantânea e leve",
        "code_b2": "• Atalhos de teclado externo",
    },
    "ru": {
        "hdr_l1": "Пишите легко",
        "hdr_l2": "и с удовольствием.",
        "hdr_sub1": "От быстрых заметок до схем, формул и кода.",
        "hdr_sub2": "Мгновенный запуск, без рекламы и 100% офлайн.",
        "srch_p1": "Пишите легко ",
        "srch_p2": "и с удовольствием.",
        "pills": ("Простые заметки", "Mermaid и формулы LaTeX", "65 языков · Без рекламы · Офлайн"),
        "mm_nodes": ("Клиент", "API Gateway", "Сервер", "Быстрый кэш"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// 65 языков и мультикурсор",
        "code_b1": "• Мгновенный старт и лёгкость",
        "code_b2": "• Горячие клавиши клавиатуры",
    },
    "it": {
        "hdr_l1": "Scrivere diventa",
        "hdr_l2": "leggero e naturale.",
        "hdr_sub1": "Dalle note quotidiane a grafici, formule e codice.",
        "hdr_sub2": "Pronto all’istante, senza pubblicità e 100% offline.",
        "srch_p1": "Scrivere diventa ",
        "srch_p2": "leggero e naturale.",
        "pills": ("Note semplici e veloci", "Mermaid e LaTeX live", "65 linguaggi · Zero pub · Offline"),
        "mm_nodes": ("Client", "API Gateway", "Server App", "Cache rapida"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// 65 linguaggi e multi-cursore",
        "code_b1": "• Avvio istantaneo e leggero",
        "code_b2": "• Scorciatoie tastiera esterna",
    },
    "pl": {
        "hdr_l1": "Pisanie lekkie",
        "hdr_l2": "i przyjemne.",
        "hdr_sub1": "Od codziennych notatek po diagramy, wzory i kod.",
        "hdr_sub2": "Gotowy od razu po otwarciu — bez reklam i offline.",
        "srch_p1": "Pisanie lekkie ",
        "srch_p2": "i przyjemne.",
        "pills": ("Proste, szybkie notatki", "Diagramy Mermaid i LaTeX", "65 języków · Bez reklam · Offline"),
        "mm_nodes": ("Klient", "API Gateway", "Serwer App", "Szybki cache"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// 65 języków i wielokursor",
        "code_b1": "• Natychmiastowy start i lekkość",
        "code_b2": "• Obsługa skrótów klawiszowych",
    },
    "nl": {
        "hdr_l1": "Schrijf licht,",
        "hdr_l2": "rustig en snel.",
        "hdr_sub1": "Van snelle notities tot diagrammen, formules en code.",
        "hdr_sub2": "Direct klaar voor gebruik, reclamevrij en offline.",
        "srch_p1": "Schrijf licht, ",
        "srch_p2": "rustig en snel.",
        "pills": ("Simpele notities", "Live Mermaid & LaTeX", "65 talen · Geen reclame · Offline"),
        "mm_nodes": ("Client", "API Gateway", "App-server", "Snelle cache"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// 65 talen & multi-cursor",
        "code_b1": "• Directe start & laag geheugen",
        "code_b2": "• Sneltoetsen voor toetsenbord",
    },
    "tr": {
        "hdr_l1": "Yazmanın En Hafif",
        "hdr_l2": "ve Keyifli Hali.",
        "hdr_sub1": "Günlük notlardan şemalara, formüllere ve koda.",
        "hdr_sub2": "Açtığınız anda yazmaya hazır, reklamsız ve çevrimdışı.",
        "srch_p1": "Yazmanın En Hafif ",
        "srch_p2": "ve Keyifli Hali.",
        "pills": ("Sade ve Hızlı Notlar", "Canlı Mermaid ve LaTeX", "65 Dil · Reklamsız · Çevrimdışı"),
        "mm_nodes": ("İstemci", "API Gateway", "Uygulama Sunucusu", "Hızlı Önbellek"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// 65 dil ve çoklu imleç",
        "code_b1": "• Anında açılış ve düşük bellek",
        "code_b2": "• Harici klavye kısayolları",
    },
    "vi": {
        "hdr_l1": "Viết nhẹ nhàng,",
        "hdr_l2": "mượt mà tức thì.",
        "hdr_sub1": "Từ ghi chú hằng ngày đến sơ đồ, công thức và mã.",
        "hdr_sub2": "Mở là viết ngay — không quảng cáo, 100% ngoại tuyến.",
        "srch_p1": "Viết nhẹ nhàng, ",
        "srch_p2": "mượt mà tức thì.",
        "pills": ("Ghi chú đơn giản", "Sơ đồ Mermaid & LaTeX", "65 ngôn ngữ · Không QC · Ngoại tuyến"),
        "mm_nodes": ("Máy khách", "API Gateway", "Máy chủ App", "Bộ đệm nhanh"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// 65 ngôn ngữ & đa con trỏ",
        "code_b1": "• Khởi động tức thì, siêu nhẹ",
        "code_b2": "• Hỗ trợ phím tắt bàn phím rời",
    },
    "uk": {
        "hdr_l1": "Пишіть легко",
        "hdr_l2": "та із задоволенням.",
        "hdr_sub1": "Від щоденних нотаток до схем, формул і коду.",
        "hdr_sub2": "Миттєвий запуск, без реклами та 100% офлайн.",
        "srch_p1": "Пишіть легко ",
        "srch_p2": "та із задоволенням.",
        "pills": ("Прості нотатки", "Mermaid і формули LaTeX", "65 мов · Без реклами · Офлайн"),
        "mm_nodes": ("Клієнт", "API Gateway", "Сервер", "Швидкий кеш"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// 65 мов та мультикурсор",
        "code_b1": "• Миттєвий старт і легкість",
        "code_b2": "• Підтримка клавіатурних скорочень",
    },
    "id": {
        "hdr_l1": "Menulis Lebih",
        "hdr_l2": "Ringan & Nyaman.",
        "hdr_sub1": "Dari catatan harian hingga diagram, rumus & kode.",
        "hdr_sub2": "Siap diketik seketika, tanpa iklan & 100% offline.",
        "srch_p1": "Menulis Lebih ",
        "srch_p2": "Ringan & Nyaman.",
        "pills": ("Catatan Simpel & Cepat", "Mermaid & LaTeX Live", "65 Bahasa · Tanpa Iklan · Offline"),
        "mm_nodes": ("Klien", "API Gateway", "Server App", "Cache Cepat"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// 65 bahasa & multi-kursor",
        "code_b1": "• Buka instan & hemat memori",
        "code_b2": "• Pintasan papan ketik eksternal",
    },
    "cs": {
        "hdr_l1": "Psaní s lehkostí",
        "hdr_l2": "a radostí.",
        "hdr_sub1": "Od rychlých poznámek po diagramy, vzorce a kód.",
        "hdr_sub2": "Okamžitý start, bez reklam a 100% offline.",
        "srch_p1": "Psaní s lehkostí ",
        "srch_p2": "a radostí.",
        "pills": ("Jednoduché poznámky", "Živé Mermaid a LaTeX", "65 jazyků · Bez reklam · Offline"),
        "mm_nodes": ("Klient", "API Gateway", "App Server", "Rychlá cache"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// 65 jazyků a multi-kurzor",
        "code_b1": "• Okamžité spuštění a lehkost",
        "code_b2": "• Klávesové zkratky pro iPad a Mac",
    },
    "sv": {
        "hdr_l1": "Skriv lätt,",
        "hdr_l2": "lugnt och snabbt.",
        "hdr_sub1": "Från snabba anteckningar till diagram, formler & kod.",
        "hdr_sub2": "Redo direkt vid start — reklamfritt och 100 % offline.",
        "srch_p1": "Skriv lätt, ",
        "srch_p2": "lugnt och snabbt.",
        "pills": ("Enkla anteckningar", "Mermaid & LaTeX live", "65 språk · Reklamfritt · Offline"),
        "mm_nodes": ("Klient", "API Gateway", "Appserver", "Snabbcache"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// 65 språk & multipekare",
        "code_b1": "• Omedelbar start & låg minnesbruk",
        "code_b2": "• Kortkommandon för tangentbord",
    },
    "th": {
        "hdr_l1": "ให้ทุกเวลาการเขียน",
        "hdr_l2": "เบาสบายและลื่นไหล",
        "hdr_sub1": "ตั้งแต่จดโน้ตทั่วไปจนถึงแผนภาพ สมการ และโค้ด",
        "hdr_sub2": "เปิดปุ๊บเขียนได้ทันที ไม่มีโฆษณา ออฟไลน์ 100%",
        "srch_p1": "ให้ทุกเวลาการเขียน ",
        "srch_p2": "เบาสบายและลื่นไหล",
        "pills": ("จดโน้ตเรียบง่ายสบายตา", "แผนภาพ Mermaid & สมการ", "65 ภาษา · ไร้โฆษณา · ออฟไลน์"),
        "mm_nodes": ("ไคลเอนต์", "API Gateway", "แอปเซิร์ฟเวอร์", "แคชความเร็วสูง"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// ไฮไลต์ 65 ภาษา & มัลติเคอร์เซอร์",
        "code_b1": "• เปิดใช้งานทันที ประหยัดหน่วยความจำ",
        "code_b2": "• รองรับคีย์ลัดคีย์บอร์ดแยกเต็มรูปแบบ",
    },
    "hi": {
        "hdr_l1": "लिखने का अनुभव,",
        "hdr_l2": "और भी हल्का व सहज।",
        "hdr_sub1": "दैनिक नोट्स से लेकर डायग्राम, सूत्र और कोड तक।",
        "hdr_sub2": "खोलते ही तुरंत लिखें — विज्ञापन-मुक्त और 100% ऑफ़लाइन।",
        "srch_p1": "लिखने का अनुभव, ",
        "srch_p2": "और भी हल्का व सहज।",
        "pills": ("सरल और तेज़ नोट्स", "Mermaid डायग्राम व LaTeX", "65 भाषाएँ · विज्ञापन-मुक्त · ऑफ़लाइन"),
        "mm_nodes": ("क्लाइंट", "API Gateway", "ऐप सर्वर", "फ़ास्ट कैश"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// 65 भाषाएँ और मल्टी-कर्सर",
        "code_b1": "• तुरंत स्टार्टअप और कम मेमोरी",
        "code_b2": "• एक्सटर्नल कीबोर्ड शॉर्टकट सपोर्ट",
    },
    "ro": {
        "hdr_l1": "Scrie ușor,",
        "hdr_l2": "rapid și plăcut.",
        "hdr_sub1": "De la notițe zilnice la diagrame, formule și cod.",
        "hdr_sub2": "Gata de scris instantaneu, fără reclame și offline.",
        "srch_p1": "Scrie ușor, ",
        "srch_p2": "rapid și plăcut.",
        "pills": ("Notițe simple și clare", "Mermaid și LaTeX live", "65 limbaje · Fără reclame · Offline"),
        "mm_nodes": ("Client", "API Gateway", "Server App", "Cache rapid"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// 65 limbaje și multi-cursor",
        "code_b1": "• Pornire instantanee și ușoară",
        "code_b2": "• Scurtături tastatură externă",
    },
    "hu": {
        "hdr_l1": "Írás könnyedén",
        "hdr_l2": "és gördülékenyen.",
        "hdr_sub1": "A napi jegyzetektől a diagramokig, képletekig és kódig.",
        "hdr_sub2": "Azonnal indul, reklámmentes és 100% offline.",
        "srch_p1": "Írás könnyedén ",
        "srch_p2": "és gördülékenyen.",
        "pills": ("Egyszerű jegyzetek", "Élő Mermaid és LaTeX", "65 nyelv · Reklámmentes · Offline"),
        "mm_nodes": ("Kliens", "API Gateway", "App-szerver", "Gyorsítótár"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// 65 nyelv és több kurzor",
        "code_b1": "• Azonnali indítás, kis memória",
        "code_b2": "• Külső billentyűparancsok",
    },
    "el": {
        "hdr_l1": "Γράψτε άνετα,",
        "hdr_l2": "γρήγορα κι ανάλαφρα.",
        "hdr_sub1": "Από απλές σημειώσεις έως διαγράμματα, τύπους & κώδικα.",
        "hdr_sub2": "Έτοιμο στη στιγμή, χωρίς διαφημίσεις και 100% offline.",
        "srch_p1": "Γράψτε άνετα, ",
        "srch_p2": "γρήγορα κι ανάλαφρα.",
        "pills": ("Απλές σημειώσεις", "Ζωντανά Mermaid & LaTeX", "65 γλώσσες · Χωρίς διαφ. · Offline"),
        "mm_nodes": ("Πελάτης", "API Gateway", "Διακομιστής", "Γρήγορη Cache"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// 65 γλώσσες & πολλαπλοί δρομείς",
        "code_b1": "• Άμεση εκκίνηση & χαμηλή μνήμη",
        "code_b2": "• Συντομεύσεις πληκτρολογίου",
    },
    "da": {
        "hdr_l1": "Skriv let,",
        "hdr_l2": "roligt og hurtigt.",
        "hdr_sub1": "Fra hurtige noter til diagrammer, formler og kode.",
        "hdr_sub2": "Klar med det samme — reklamefri og 100 % offline.",
        "srch_p1": "Skriv let, ",
        "srch_p2": "roligt og hurtigt.",
        "pills": ("Enkle daglige noter", "Live Mermaid & LaTeX", "65 sprog · Ingen reklamer · Offline"),
        "mm_nodes": ("Klient", "API Gateway", "App-server", "Hurtig cache"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// 65 sprog & multi-markør",
        "code_b1": "• Øjeblikkelig start & lav hukommelse",
        "code_b2": "• Genveje til eksternt tastatur",
    },
    "fi": {
        "hdr_l1": "Kirjoita kevyesti",
        "hdr_l2": "ja vaivattomasti.",
        "hdr_sub1": "Pikamuistiinpanoista kaavioihin, kaavoihin ja koodiin.",
        "hdr_sub2": "Valmis heti avattaessa — mainokseton ja 100 % offline.",
        "srch_p1": "Kirjoita kevyesti ",
        "srch_p2": "ja vaivattomasti.",
        "pills": ("Selkeät muistiinpanot", "Mermaid & LaTeX livenä", "65 kieltä · Ei mainoksia · Offline"),
        "mm_nodes": ("Asiakas", "API Gateway", "Sovelluspalvelin", "Pikavälimuisti"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// 65 kieltä & monikohdistin",
        "code_b1": "• Välitön käynnistys & kevyt",
        "code_b2": "• Ulkoisen näppäimistön pikanäppäimet",
    },
    "nb": {
        "hdr_l1": "Skriv lett,",
        "hdr_l2": "rolig og raskt.",
        "hdr_sub1": "Fra raske notater til diagrammer, formler og kode.",
        "hdr_sub2": "Klar på et øyeblikk — reklamefri og 100 % offline.",
        "srch_p1": "Skriv lett, ",
        "srch_p2": "rolig og raskt.",
        "pills": ("Enkle daglige notater", "Live Mermaid & LaTeX", "65 språk · Reklamefri · Offline"),
        "mm_nodes": ("Klient", "API Gateway", "App-tjener", "Hurtigbuffer"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// 65 språk & multimarkør",
        "code_b1": "• Øyeblikkelig start & lettvekts",
        "code_b2": "• Hurtigtaster for tastatur",
    },
    "ms": {
        "hdr_l1": "Menulis Lebih",
        "hdr_l2": "Ringan & Selesa.",
        "hdr_sub1": "Daripada nota harian hingga rajah, formula & kod.",
        "hdr_sub2": "Buka dan terus menaip — tanpa iklan & luar talian.",
        "srch_p1": "Menulis Lebih ",
        "srch_p2": "Ringan & Selesa.",
        "pills": ("Nota Ringkas & Pantas", "Mermaid & LaTeX Langsung", "65 Bahasa · Tanpa Iklan · Luar Talian"),
        "mm_nodes": ("Klien", "API Gateway", "Pelayan App", "Cache Pantas"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// 65 bahasa & multi-kursor",
        "code_b1": "• Mula serta-merta & jimat memori",
        "code_b2": "• Pintasan papan kekunci luaran",
    },
    "sk": {
        "hdr_l1": "Písanie s ľahkosťou",
        "hdr_l2": "a radosťou.",
        "hdr_sub1": "Od rýchlych poznámok po diagramy, vzorce a kód.",
        "hdr_sub2": "Okamžitý štart, bez reklám a 100 % offline.",
        "srch_p1": "Písanie s ľahkosťou ",
        "srch_p2": "a radosťou.",
        "pills": ("Jednoduché poznámky", "Živé Mermaid a LaTeX", "65 jazykov · Bez reklám · Offline"),
        "mm_nodes": ("Klient", "API Gateway", "App Server", "Rýchla cache"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// 65 jazykov a multi-kurzor",
        "code_b1": "• Okamžité spustenie a ľahkosť",
        "code_b2": "• Klávesové skratky pre iPad a Mac",
    },
    "ar": {
        "hdr_l1": "اجعل وقت الكتابة",
        "hdr_l2": "أخفّ وأكثر سلاسة.",
        "hdr_sub1": "من الملاحظات اليومية إلى المخططات والمعادلات والبرمجة.",
        "hdr_sub2": "يفتح فوراً بدون إعلانات ويعمل بالكامل دون إنترنت.",
        "srch_p1": "اجعل وقت الكتابة ",
        "srch_p2": "أخفّ وأكثر سلاسة.",
        "pills": ("ملاحظات بسيطة ومريحة", "مخططات Mermaid ومعادلات", "65 لغة · بدون إعلانات · دون إنترنت"),
        "mm_nodes": ("العميل", "API Gateway", "خادم التطبيق", "ذاكرة سريعة"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// 65 لغة وتحرير متعدد المؤشرات",
        "code_b1": "• تشغيل فوري وخفيف على الذاكرة",
        "code_b2": "• دعم اختصارات لوحة المفاتيح",
    },
    "he": {
        "hdr_l1": "להפוך כל רגע כתיבה",
        "hdr_l2": "לקליל ונעים יותר.",
        "hdr_sub1": "מפתקים יומיים ועד תרשימים, נוסחאות וקוד.",
        "hdr_sub2": "נפתח מיד לכתיבה — ללא פרסומות ו-100% אופליין.",
        "srch_p1": "להפוך את הכתיבה ",
        "srch_p2": "לקלילה ונעימה.",
        "pills": ("פתקים פשוטים ונוחים", "תרשימי Mermaid ונוסחאות", "65 שפות · ללא פרסומות · אופליין"),
        "mm_nodes": ("לקוח", "API Gateway", "שרת יישום", "מטמון מהיר"),
        "mm_badge": "Mermaid SVG",
        "code_comment": "// 65 שפות ועריכת ריבוי סמנים",
        "code_b1": "• פתיחה מיידית וחיסכון בזיכרון",
        "code_b2": "• תמיכה בקיצורי מקלדת חיצונית",
    },
}


def _html_esc(s: str) -> str:
    return (
        s.replace("&", "&amp;")
        .replace("<", "&lt;")
        .replace(">", "&gt;")
        .replace('"', "&quot;")
    )


def _ui_fonts_for_prefix(prefix: str) -> str:
    if prefix == "zh_cn":
        return "'Microsoft YaHei UI', 'PingFang SC', 'Noto Sans CJK SC', 'Noto Sans SC', -apple-system, sans-serif"
    if prefix == "zh_tw":
        return "'Microsoft JhengHei UI', 'PingFang TC', 'Noto Sans CJK TC', 'Noto Sans TC', -apple-system, sans-serif"
    if prefix == "ko":
        return "'Malgun Gothic', 'Apple SD Gothic Neo', 'Noto Sans CJK KR', 'Noto Sans KR', -apple-system, sans-serif"
    if prefix == "th":
        return "'Leelawadee UI', 'Thonburi', 'Noto Sans Thai', 'Noto Sans', -apple-system, sans-serif"
    if prefix == "hi":
        return "'Nirmala UI', 'Kohinoor Devanagari', 'Noto Sans Devanagari', 'Noto Sans', -apple-system, sans-serif"
    if prefix == "ja":
        return "'Hiragino Sans', 'Yu Gothic UI', 'Meiryo UI', 'Noto Sans CJK JP', 'Noto Sans JP', -apple-system, sans-serif"
    return "-apple-system, 'Segoe UI', 'Noto Sans', 'DejaVu Sans', 'Noto Sans CJK JP', sans-serif"


def _code_fonts_for_prefix(prefix: str) -> str:
    ui = _ui_fonts_for_prefix(prefix)
    return f"'Consolas', 'SF Mono', 'DejaVu Sans Mono', 'Noto Sans Mono', {ui}, monospace"


def get_miu_clear_icon_uri() -> str:
    p = REPO_ROOT / "macOS" / "miu_iOS" / "Assets.xcassets" / "AppIcon.appiconset" / "miu_clear.png"
    if not p.is_file():
        p = REPO_ROOT / "package" / "Images" / "Square44x44Logo.altform-unplated_targetsize-256.png"
    b64 = base64.b64encode(p.read_bytes()).decode("ascii")
    return f"data:image/png;base64,{b64}"


def silk_aurora_bg_svg(vw: int, vh: int) -> str:
    return f"""
    <svg class="bg-svg" viewBox="0 0 {vw} {vh}" width="{vw}" height="{vh}" xmlns="http://www.w3.org/2000/svg">
      <defs>
        <linearGradient id="baseA" x1="0%" y1="0%" x2="100%" y2="100%">
          <stop offset="0%" stop-color="#EAF1FD"/>
          <stop offset="48%" stop-color="#F3F0FA"/>
          <stop offset="100%" stop-color="#FCF2ED"/>
        </linearGradient>
        <linearGradient id="rib1" x1="0%" y1="100%" x2="100%" y2="0%">
          <stop offset="0%" stop-color="#38BDF8" stop-opacity="0.38"/>
          <stop offset="50%" stop-color="#818CF8" stop-opacity="0.30"/>
          <stop offset="100%" stop-color="#E879F9" stop-opacity="0.34"/>
        </linearGradient>
        <linearGradient id="rib2" x1="0%" y1="0%" x2="100%" y2="100%">
          <stop offset="0%" stop-color="#C084FC" stop-opacity="0.26"/>
          <stop offset="52%" stop-color="#F472B6" stop-opacity="0.28"/>
          <stop offset="100%" stop-color="#FB923C" stop-opacity="0.26"/>
        </linearGradient>
        <linearGradient id="topSheen" x1="0%" y1="0%" x2="100%" y2="0%">
          <stop offset="0%" stop-color="#FFFFFF" stop-opacity="0.15"/>
          <stop offset="50%" stop-color="#FFFFFF" stop-opacity="0.55"/>
          <stop offset="100%" stop-color="#FFFFFF" stop-opacity="0.15"/>
        </linearGradient>
        <radialGradient id="glowSky" cx="50%" cy="50%" r="50%">
          <stop offset="0%" stop-color="#7DD3FC" stop-opacity="0.48"/>
          <stop offset="100%" stop-color="#7DD3FC" stop-opacity="0"/>
        </radialGradient>
        <radialGradient id="glowRose" cx="50%" cy="50%" r="50%">
          <stop offset="0%" stop-color="#F9A8D4" stop-opacity="0.44"/>
          <stop offset="100%" stop-color="#F9A8D4" stop-opacity="0"/>
        </radialGradient>
        <radialGradient id="glowPeach" cx="50%" cy="50%" r="50%">
          <stop offset="0%" stop-color="#FDBA74" stop-opacity="0.34"/>
          <stop offset="100%" stop-color="#FDBA74" stop-opacity="0"/>
        </radialGradient>
      </defs>
      <rect width="{vw}" height="{vh}" fill="url(#baseA)"/>
      <circle cx="{int(vw * 0.22)}" cy="{int(vh * 0.30)}" r="{int(vh * 0.56)}" fill="url(#glowSky)"/>
      <circle cx="{int(vw * 0.76)}" cy="{int(vh * 0.36)}" r="{int(vh * 0.58)}" fill="url(#glowRose)"/>
      <circle cx="{int(vw * 0.52)}" cy="{int(vh * 0.78)}" r="{int(vh * 0.52)}" fill="url(#glowPeach)"/>

      <path d="M -100 {int(vh * 0.24)}
               C {int(vw * 0.24)} {int(vh * 0.06)}, {int(vw * 0.52)} {int(vh * 0.34)}, {int(vw * 0.80)} {int(vh * 0.14)}
               C {int(vw * 0.92)} {int(vh * 0.06)}, {int(vw * 0.98)} {int(vh * 0.12)}, {vw + 100} {int(vh * 0.10)}
               L {vw + 100} {int(vh * 0.32)}
               C {int(vw * 0.86)} {int(vh * 0.36)}, {int(vw * 0.64)} {int(vh * 0.44)}, {int(vw * 0.38)} {int(vh * 0.28)}
               C {int(vw * 0.18)} {int(vh * 0.18)}, {int(vw * 0.06)} {int(vh * 0.34)}, -100 {int(vh * 0.38)} Z"
            fill="url(#topSheen)"/>

      <path d="M -100 {int(vh * 0.64)}
               C {int(vw * 0.22)} {int(vh * 0.32)}, {int(vw * 0.46)} {int(vh * 0.82)}, {int(vw * 0.74)} {int(vh * 0.36)}
               C {int(vw * 0.88)} {int(vh * 0.16)}, {int(vw * 0.96)} {int(vh * 0.22)}, {vw + 100} {int(vh * 0.26)}
               L {vw + 100} {int(vh * 0.62)}
               C {int(vw * 0.88)} {int(vh * 0.50)}, {int(vw * 0.74)} {int(vh * 0.74)}, {int(vw * 0.50)} {int(vh * 0.94)}
               C {int(vw * 0.28)} {int(vh * 1.08)}, {int(vw * 0.10)} {int(vh * 0.82)}, -100 {int(vh * 0.92)} Z"
            fill="url(#rib1)"/>
      <path d="M -80 {int(vh * 0.32)}
               C {int(vw * 0.20)} {int(vh * 0.16)}, {int(vw * 0.48)} {int(vh * 0.54)}, {int(vw * 0.76)} {int(vh * 0.24)}
               C {int(vw * 0.90)} {int(vh * 0.12)}, {int(vw * 0.98)} {int(vh * 0.18)}, {vw + 80} {int(vh * 0.14)}
               L {vw + 80} {int(vh * 0.38)}
               C {int(vw * 0.88)} {int(vh * 0.44)}, {int(vw * 0.70)} {int(vh * 0.44)}, {int(vw * 0.44)} {int(vh * 0.68)}
               C {int(vw * 0.22)} {int(vh * 0.78)}, {int(vw * 0.08)} {int(vh * 0.48)}, -80 {int(vh * 0.54)} Z"
            fill="url(#rib2)"/>
    </svg>
    """


def build_mermaid_flow_svg(nodes: tuple[str, str, str, str]) -> str:
    n_cli, n_gw, n_srv, n_cache = (_html_esc(x) for x in nodes)
    return f"""
    <svg class="mm-svg" viewBox="0 0 280 176" width="100%" height="100%" xmlns="http://www.w3.org/2000/svg">
      <defs>
        <marker id="arr" viewBox="0 0 10 10" refX="7" refY="5" markerWidth="6" markerHeight="6" orient="auto-start-reverse">
          <path d="M 0 1.5 L 8 5 L 0 8.5 z" fill="#64748B"/>
        </marker>
      </defs>
      <rect x="74" y="8" width="132" height="34" rx="9" fill="#FFFFFF" stroke="#94A3B8" stroke-width="1.8"/>
      <text class="mm-txt" data-maxw="114" x="140" y="29" text-anchor="middle" font-size="13" font-weight="700" fill="#1E293B">{n_cli}</text>
      <line x1="140" y1="42" x2="140" y2="62" stroke="#64748B" stroke-width="1.8" marker-end="url(#arr)"/>

      <polygon points="140,64 210,91 140,118 70,91" fill="#EFF6FF" stroke="#2563EB" stroke-width="2"/>
      <text class="mm-txt" data-maxw="92" x="140" y="95" text-anchor="middle" font-size="12.5" font-weight="800" fill="#1D4ED8">{n_gw}</text>

      <path d="M 102 104 L 64 132" stroke="#64748B" stroke-width="1.8" fill="none" marker-end="url(#arr)"/>
      <path d="M 178 104 L 216 132" stroke="#64748B" stroke-width="1.8" fill="none" marker-end="url(#arr)"/>

      <rect x="6" y="134" width="118" height="33" rx="8" fill="#ECFDF5" stroke="#10B981" stroke-width="1.8"/>
      <text class="mm-txt" data-maxw="102" x="65" y="155" text-anchor="middle" font-size="12" font-weight="700" fill="#065F46">{n_srv}</text>

      <rect x="156" y="134" width="118" height="33" rx="8" fill="#FAF5FF" stroke="#A855F7" stroke-width="1.8"/>
      <text class="mm-txt" data-maxw="102" x="215" y="155" text-anchor="middle" font-size="12" font-weight="700" fill="#6B21A8">{n_cache}</text>
    </svg>
    """


def _extract_memo_display_lines(prefix: str) -> tuple[str, list[str], list[str], str]:
    """Extract localized plain-text memo title, opening lines, bullets, and closing line from store_minimal_i18n."""
    pack = smi.get_lang_pack(prefix)
    raw_lines = pack["s1"].splitlines()
    title = raw_lines[0].strip() if raw_lines else "Notes"
    p_lines = [ln.strip() for ln in raw_lines[2:5] if ln.strip()]
    bullets = [ln.strip() for ln in raw_lines[6:10] if ln.strip()]
    closing = raw_lines[-1].strip() if raw_lines else ""
    return title, p_lines, bullets, closing


def build_prop_a_header_html(prefix: str, icon_uri: str) -> tuple[str, int, int, int]:
    """
    Proposal A - Product Page Header: 3840 x 1646 (@2x of 1920 x 823).
    Safe Area in CSS px: x in [548.5, 1371.5] (w=823), y in [246.5, 577.0] (h=330.5).
    """
    vw, vh, dpr = 1920, 823, 2
    copy = CREATIVE_LOCALE_COPY.get(prefix, CREATIVE_LOCALE_COPY["en"])
    pack = smi.get_lang_pack(prefix)
    html_lang = pack.get("html_lang", prefix)
    is_rtl = prefix in ("ar", "he")
    dir_attr = 'dir="rtl"' if is_rtl else 'dir="ltr"'
    ui_fonts = _ui_fonts_for_prefix(prefix)
    code_fonts = _code_fonts_for_prefix(prefix)

    title, p_lines, bullets, closing = _extract_memo_display_lines(prefix)
    p1 = _html_esc(p_lines[0]) if len(p_lines) > 0 else ""
    p2 = _html_esc(p_lines[1]) if len(p_lines) > 1 else ""
    b1 = _html_esc(bullets[0]) if len(bullets) > 0 else ""
    b2 = _html_esc(bullets[3] if len(bullets) > 3 else (bullets[1] if len(bullets) > 1 else ""))
    b3 = _html_esc(bullets[1]) if len(bullets) > 1 else ""
    b4 = _html_esc(closing)

    mm_svg = build_mermaid_flow_svg(copy["mm_nodes"])

    html = f"""<!DOCTYPE html>
<html lang="{html_lang}">
<head>
<meta charset="utf-8">
<style>
  * {{ box-sizing: border-box; -webkit-font-smoothing: antialiased; }}
  html, body {{
    margin: 0; padding: 0; width: {vw}px; height: {vh}px; overflow: hidden;
    font-family: {ui_fonts}; background: #F0F3FA;
  }}
  .canvas {{ position: relative; width: {vw}px; height: {vh}px; overflow: hidden; }}
  .bg-svg {{ position: absolute; inset: 0; width: 100%; height: 100%; z-index: 0; }}

  /* Copy column strictly inside Safe Area [556..912, 252..570] */
  .copy-col {{
    position: absolute;
    left: 556px;
    top: 254px;
    width: 352px;
    height: 316px;
    z-index: 4;
    display: flex;
    flex-direction: column;
    align-items: {'flex-end' if is_rtl else 'flex-start'};
    justify-content: center;
    gap: 15px;
    text-align: {'right' if is_rtl else 'left'};
  }}
  .brand-pill {{
    display: inline-flex;
    align-items: center;
    gap: 10px;
    padding: 7px 16px 7px 9px;
    border-radius: 999px;
    background: rgba(255, 255, 255, 0.86);
    backdrop-filter: blur(18px);
    border: 1.5px solid #FFFFFF;
    box-shadow: 0 8px 22px rgba(15, 23, 42, 0.07);
    direction: ltr;
  }}
  .brand-icon {{
    width: 28px; height: 28px; border-radius: 7px;
    background: #FFFFFF; padding: 2px;
    box-shadow: 0 2px 6px rgba(15, 23, 42, 0.08);
  }}
  .brand-tag {{
    font-size: 13.5px; font-weight: 800; color: #334155; letter-spacing: 0.02em; white-space: nowrap;
  }}
  .hero-title {{
    margin: 0;
    font-size: 46px;
    font-weight: 800;
    line-height: 1.28;
    letter-spacing: 0.01em;
    color: #13161C;
    max-width: 352px;
  }}
  .ht-line {{ white-space: nowrap; display: block; }}
  .hero-title .grad {{
    display: inline-block;
    padding-right: 0.14em;
    background: linear-gradient(135deg, #2563EB 0%, #9333EA 54%, #EC4899 100%);
    -webkit-background-clip: text;
    -webkit-text-fill-color: transparent;
  }}
  .hero-sub {{
    margin: 0;
    font-size: 15.5px;
    font-weight: 700;
    line-height: 1.58;
    letter-spacing: 0.01em;
    color: #3E4859;
    max-width: 352px;
  }}
  .hs-line {{ display: block; white-space: nowrap; }}

  .glass-card {{
    position: absolute;
    background: rgba(255, 255, 255, 0.84);
    backdrop-filter: blur(28px) saturate(150%);
    border: 1.5px solid rgba(255, 255, 255, 0.96);
    outline: 1px solid rgba(15, 23, 42, 0.07);
    box-shadow: 0 24px 54px rgba(15, 23, 42, 0.12), inset 0 1px 0 #FFFFFF;
    border-radius: 22px;
    overflow: hidden;
  }}
  .back-diagram-card {{
    left: 1148px;
    top: 238px;
    width: 326px;
    height: 416px;
    transform: rotate(2.4deg);
    background: rgba(255, 255, 255, 0.88);
    z-index: 2;
    display: flex;
    flex-direction: column;
  }}
  .front-memo-card {{
    left: 916px;
    top: 266px;
    width: 308px;
    height: 468px;
    background: rgba(255, 255, 255, 0.92);
    z-index: 3;
    display: flex;
    flex-direction: column;
  }}
  .mini-tb {{
    height: 34px;
    padding: 0 15px;
    display: flex;
    align-items: center;
    justify-content: space-between;
    border-bottom: 1px solid rgba(15, 23, 42, 0.07);
    font-size: 12px;
    font-weight: 800;
    color: #475569;
    background: rgba(255, 255, 255, 0.55);
    flex-shrink: 0;
  }}
  .dots {{ display: flex; gap: 5px; }}
  .dots span {{ width: 9px; height: 9px; border-radius: 50%; }}
  .d1 {{ background: #FF5F57; }} .d2 {{ background: #FEBC2E; }} .d3 {{ background: #28C840; }}
  .diag-body {{
    padding: 12px 14px 16px 76px;
    display: flex;
    flex-direction: column;
    gap: 12px;
  }}
  .math-chip {{
    align-self: flex-end;
    padding: 6px 13px;
    border-radius: 10px;
    background: #171920;
    color: #F8FAFC;
    font-size: 13px;
    font-family: 'Cambria Math', 'DejaVu Serif', 'Noto Serif', 'Times New Roman', serif;
    letter-spacing: 0.03em;
    box-shadow: 0 8px 18px rgba(15, 23, 42, 0.18);
  }}
  .memo-lines {{
    padding: 15px 16px;
    font-family: {code_fonts};
    font-size: 13.2px;
    line-height: 1.76;
    letter-spacing: 0.01em;
    color: #1E293B;
  }}
  .ml-row {{ display: flex; white-space: nowrap; overflow: hidden; }}
  .ml-ln {{ width: 22px; color: #94A3B8; font-size: 11px; flex-shrink: 0; direction: ltr; text-align: left; }}
  .ml-txt {{ overflow: hidden; text-overflow: ellipsis; }}
  .ml-title {{ font-weight: 800; color: #0F172A; }}
  .caret {{
    display: inline-block; width: 2.2px; height: 1.15em;
    background: #007AFF; vertical-align: text-bottom; margin-left: 2px;
  }}
  .bottom-fade {{
    position: absolute;
    left: 0; right: 0; bottom: 0;
    height: 120px;
    background: linear-gradient(to bottom, rgba(244, 246, 252, 0), rgba(248, 249, 253, 0.92));
    z-index: 5;
    pointer-events: none;
  }}
</style>
</head>
<body>
  <div class="canvas">
    {silk_aurora_bg_svg(vw, vh)}

    <div class="copy-col" id="safe-copy" {dir_attr}>
      <div class="brand-pill">
        <img class="brand-icon" src="{icon_uri}" alt="">
        <span class="brand-tag">miu &nbsp;·&nbsp; Text / Markdown / Code</span>
      </div>
      <h1 class="hero-title" id="hdr-title">
        <span class="ht-line">{_html_esc(copy["hdr_l1"])}</span>
        <span class="ht-line"><span class="grad">{_html_esc(copy["hdr_l2"])}</span></span>
      </h1>
      <p class="hero-sub" id="hdr-sub">
        <span class="hs-line">{_html_esc(copy["hdr_sub1"])}</span>
        <span class="hs-line">{_html_esc(copy["hdr_sub2"])}</span>
      </p>
    </div>

    <div class="glass-card back-diagram-card">
      <div class="mini-tb" style="padding-left:84px;">
        <span>Live Preview</span>
        <span style="color:#2563EB;">SVG · Offline</span>
      </div>
      <div class="diag-body">
        <div style="height:172px;">{mm_svg}</div>
        <div class="math-chip">∫ e<sup>−αx²</sup> dx = √(π / α)</div>
      </div>
    </div>

    <div class="glass-card front-memo-card">
      <div class="mini-tb">
        <div class="dots"><span class="d1"></span><span class="d2"></span><span class="d3"></span></div>
        <span style="color:#1E293B;">memo.txt</span>
        <span style="color:#64748B;font-weight:700;">UTF-8</span>
      </div>
      <div class="memo-lines" {dir_attr}>
        <div class="ml-row"><span class="ml-ln">1</span><span class="ml-txt ml-title">{_html_esc(title)}</span></div>
        <div class="ml-row"><span class="ml-ln">2</span><span>&nbsp;</span></div>
        <div class="ml-row"><span class="ml-ln">3</span><span class="ml-txt">{p1}</span></div>
        <div class="ml-row"><span class="ml-ln">4</span><span class="ml-txt">{p2}</span></div>
        <div class="ml-row"><span class="ml-ln">5</span><span>&nbsp;</span></div>
        <div class="ml-row"><span class="ml-ln">6</span><span class="ml-txt">{b1}</span></div>
        <div class="ml-row"><span class="ml-ln">7</span><span class="ml-txt">{b2}<span class="caret"></span></span></div>
        <div class="ml-row"><span class="ml-ln">8</span><span>&nbsp;</span></div>
        <div class="ml-row"><span class="ml-ln">9</span><span class="ml-txt" style="color:#64748B;">{b3}</span></div>
        <div class="ml-row"><span class="ml-ln">10</span><span class="ml-txt" style="color:#64748B;">{b4}</span></div>
      </div>
    </div>

    <div class="bottom-fade"></div>
  </div>
</body>
</html>
"""
    return html, vw, vh, dpr


def build_prop_a_search_html(prefix: str, icon_uri: str) -> tuple[str, int, int, int]:
    """
    Proposal A - Search Results: 3840 x 2560 (@2x of 1920 x 1280, 3:2).
    Safe Area in CSS px: x in [418, 1502] (w=1084), y in [382.5, 897.5] (h=515).
    """
    vw, vh, dpr = 1920, 1280, 2
    copy = CREATIVE_LOCALE_COPY.get(prefix, CREATIVE_LOCALE_COPY["en"])
    pack = smi.get_lang_pack(prefix)
    html_lang = pack.get("html_lang", prefix)
    is_rtl = prefix in ("ar", "he")
    dir_attr = 'dir="rtl"' if is_rtl else 'dir="ltr"'
    ui_fonts = _ui_fonts_for_prefix(prefix)
    code_fonts = _code_fonts_for_prefix(prefix)

    title, p_lines, bullets, closing = _extract_memo_display_lines(prefix)
    p1 = _html_esc(p_lines[0]) if len(p_lines) > 0 else ""
    p2 = _html_esc(p_lines[1]) if len(p_lines) > 1 else ""
    p3 = _html_esc(p_lines[2]) if len(p_lines) > 2 else ""
    b1 = _html_esc(bullets[0]) if len(bullets) > 0 else ""
    b2 = _html_esc(bullets[1]) if len(bullets) > 1 else ""
    b3 = _html_esc(bullets[3] if len(bullets) > 3 else (bullets[2] if len(bullets) > 2 else ""))
    cl = _html_esc(closing)

    pill1, pill2, pill3 = (_html_esc(x) for x in copy["pills"])
    mm_svg = build_mermaid_flow_svg(copy["mm_nodes"])

    html = f"""<!DOCTYPE html>
<html lang="{html_lang}">
<head>
<meta charset="utf-8">
<style>
  * {{ box-sizing: border-box; -webkit-font-smoothing: antialiased; }}
  html, body {{
    margin: 0; padding: 0; width: {vw}px; height: {vh}px; overflow: hidden;
    font-family: {ui_fonts}; background: #EEF2FA;
  }}
  .canvas {{ position: relative; width: {vw}px; height: {vh}px; overflow: hidden; }}
  .bg-svg {{ position: absolute; inset: 0; width: 100%; height: 100%; z-index: 0; }}

  .sky-accent-bar {{
    position: absolute;
    left: 50%;
    top: 196px;
    transform: translateX(-50%);
    width: 680px;
    height: 110px;
    border-radius: 999px;
    background: radial-gradient(ellipse at center, rgba(255,255,255,0.68) 0%, rgba(255,255,255,0) 72%);
    z-index: 1;
  }}

  /* Headline & Pills strictly inside Safe Area [424..1496, 386..548] */
  .top-copy {{
    position: absolute;
    left: 424px;
    top: 386px;
    width: 1072px;
    z-index: 5;
    display: flex;
    flex-direction: column;
    align-items: center;
    gap: 18px;
    text-align: center;
  }}
  .hl-line {{
    margin: 0;
    font-size: 62px;
    font-weight: 800;
    line-height: 1.22;
    letter-spacing: 0.01em;
    color: #13161C;
    white-space: nowrap;
    max-width: 1060px;
  }}
  .hl-line .grad {{
    display: inline-block;
    padding-right: 0.14em;
    background: linear-gradient(135deg, #2563EB 0%, #9333EA 54%, #EC4899 100%);
    -webkit-background-clip: text;
    -webkit-text-fill-color: transparent;
  }}
  .pills-row {{
    display: flex;
    align-items: center;
    justify-content: center;
    gap: 14px;
    max-width: 1064px;
  }}
  .v-pill {{
    padding: 10px 22px;
    border-radius: 999px;
    background: rgba(255, 255, 255, 0.88);
    backdrop-filter: blur(18px);
    border: 1.5px solid #FFFFFF;
    box-shadow: 0 8px 20px rgba(15, 23, 42, 0.07);
    font-size: 20.5px;
    font-weight: 800;
    letter-spacing: 0.01em;
    color: #1E293B;
    display: inline-flex;
    align-items: center;
    gap: 9px;
    white-space: nowrap;
  }}
  .v-dot {{ width: 10px; height: 10px; border-radius: 50%; display: inline-block; flex-shrink: 0; }}

  .deck-card {{
    position: absolute;
    border-radius: 28px;
    overflow: hidden;
  }}
  .wing-left {{
    left: 148px;
    top: 616px;
    width: 500px;
    height: 690px;
    transform: rotate(-2.4deg);
    background: rgba(255, 255, 255, 0.86);
    backdrop-filter: blur(24px);
    border: 1.5px solid rgba(255, 255, 255, 0.96);
    outline: 1px solid rgba(15, 23, 42, 0.07);
    box-shadow: 0 28px 60px rgba(15, 23, 42, 0.11);
    z-index: 2;
    display: flex;
    flex-direction: column;
  }}
  .wing-right {{
    right: 148px;
    top: 616px;
    width: 500px;
    height: 690px;
    transform: rotate(2.4deg);
    background: #16181F;
    color: #E6EDF3;
    border: 1.5px solid rgba(255, 255, 255, 0.14);
    box-shadow: 0 28px 60px rgba(15, 23, 42, 0.22);
    z-index: 2;
    display: flex;
    flex-direction: column;
  }}
  .center-hero {{
    left: 590px;
    top: 564px;
    width: 740px;
    height: 750px;
    background: rgba(255, 255, 255, 0.93);
    backdrop-filter: blur(30px) saturate(150%);
    border: 2px solid #FFFFFF;
    outline: 1px solid rgba(15, 23, 42, 0.08);
    box-shadow: 0 34px 80px rgba(15, 23, 42, 0.16), inset 0 1px 0 #FFFFFF;
    z-index: 4;
    display: flex;
    flex-direction: column;
  }}
  .card-tb {{
    height: 48px;
    padding: 0 22px;
    display: flex;
    align-items: center;
    justify-content: space-between;
    font-size: 16px;
    font-weight: 800;
    border-bottom: 1px solid rgba(128, 128, 136, 0.16);
    flex-shrink: 0;
  }}
  .hero-ed {{
    padding: 22px 28px;
    font-family: {code_fonts};
    font-size: 21px;
    line-height: 1.80;
    letter-spacing: 0.01em;
    color: #181C24;
  }}
  .r {{ display: flex; white-space: nowrap; overflow: hidden; }}
  .ln {{ width: 36px; color: #94A3B8; font-size: 16.5px; flex-shrink: 0; direction: ltr; text-align: left; }}
  .rt {{ overflow: hidden; text-overflow: ellipsis; }}
  .caret {{
    display: inline-block; width: 3px; height: 1.15em;
    background: #007AFF; vertical-align: text-bottom; margin-left: 2px;
  }}
  .code-dark {{
    padding: 20px 24px 12px 86px;
    font-family: {code_fonts};
    font-size: 17px;
    line-height: 1.72;
    white-space: nowrap;
  }}
  .kw {{ color: #FF7B72; }} .ty {{ color: #79C0FF; }} .fn {{ color: #D2A8FF; }} .cm {{ color: #8B949E; overflow: hidden; text-overflow: ellipsis; }}
  .mc {{ background: rgba(56, 139, 253, 0.36); border-radius: 4px; padding: 0 2px; border-right: 2.5px solid #58A6FF; }}
  .math-box {{
    margin: 8px 24px 18px 86px;
    padding: 14px 16px;
    border-radius: 14px;
    background: rgba(255, 255, 255, 0.07);
    border: 1px solid rgba(255, 255, 255, 0.13);
    text-align: center;
    font-family: 'Cambria Math', 'DejaVu Serif', 'Noto Serif', 'Times New Roman', serif;
    font-size: 20px;
    color: #F8FAFC;
  }}
</style>
</head>
<body>
  <div class="canvas">
    {silk_aurora_bg_svg(vw, vh)}
    <div class="sky-accent-bar"></div>

    <div class="top-copy" id="safe-copy" {dir_attr}>
      <h1 class="hl-line" id="srch-hl"><span>{_html_esc(copy["srch_p1"])}</span><span class="grad">{_html_esc(copy["srch_p2"])}</span></h1>
      <div class="pills-row" id="srch-pills">
        <span class="v-pill"><span class="v-dot" style="background:#2563EB;"></span><span>{pill1}</span></span>
        <span class="v-pill"><span class="v-dot" style="background:#9333EA;"></span><span>{pill2}</span></span>
        <span class="v-pill"><span class="v-dot" style="background:#10B981;"></span><span>{pill3}</span></span>
      </div>
    </div>

    <div class="deck-card wing-left">
      <div class="card-tb" style="color:#475569;padding-right:86px;">
        <span>architecture.md</span>
        <span style="color:#2563EB;">{_html_esc(copy["mm_badge"])}</span>
      </div>
      <div style="padding:18px 80px 10px 18px;height:276px;">
        {mm_svg}
      </div>
      <div style="margin:12px 84px 12px 22px;padding:14px 18px;border-radius:14px;background:rgba(241,245,249,0.85);font-family:{code_fonts};font-size:15px;line-height:1.7;color:#334155;">
        <div style="color:#2563EB;font-weight:800;">```mermaid</div>
        <div>graph TD</div>
        <div>&nbsp;&nbsp;Client --&gt; Gateway</div>
        <div>&nbsp;&nbsp;Gateway --&gt; AppServer</div>
        <div>&nbsp;&nbsp;Gateway --&gt; FastCache</div>
      </div>
    </div>

    <div class="deck-card center-hero">
      <div class="card-tb" style="color:#475569;background:rgba(255,255,255,0.65);">
        <span style="display:inline-flex;align-items:center;gap:9px;">
          <img src="{icon_uri}" width="24" height="24" style="border-radius:6px;" alt="">
          <strong style="color:#0F172A;font-size:18px;">memo.txt</strong>
        </span>
        <span style="color:#64748B;font-weight:700;">9:41 &nbsp;·&nbsp; UTF-8</span>
      </div>
      <div class="hero-ed" {dir_attr}>
        <div class="r"><span class="ln">1</span><strong class="rt" style="color:#0F172A;">{_html_esc(title)}</strong></div>
        <div class="r"><span class="ln">2</span><span>&nbsp;</span></div>
        <div class="r"><span class="ln">3</span><span class="rt">{p1}</span></div>
        <div class="r"><span class="ln">4</span><span class="rt">{p2}</span></div>
        <div class="r"><span class="ln">5</span><span class="rt">{p3}<span class="caret"></span></span></div>
        <div class="r"><span class="ln">6</span><span>&nbsp;</span></div>
        <div class="r"><span class="ln">7</span><span class="rt">{b1}</span></div>
        <div class="r"><span class="ln">8</span><span class="rt">{b2}</span></div>
        <div class="r"><span class="ln">9</span><span class="rt">{b3}</span></div>
        <div class="r"><span class="ln">10</span><span>&nbsp;</span></div>
        <div class="r"><span class="ln">11</span><span class="rt" style="color:#64748B;">{cl}</span></div>
      </div>
    </div>

    <div class="deck-card wing-right">
      <div class="card-tb" style="color:#94A3B8;border-color:rgba(255,255,255,0.10);padding-left:86px;">
        <span>theme.ts / math.md</span>
        <span style="color:#79C0FF;">Code · LaTeX</span>
      </div>
      <div class="code-dark">
        <div class="cm">{_html_esc(copy["code_comment"])}</div>
        <div><span class="kw">export class</span> <span class="ty">Canvas</span> {{</div>
        <div>&nbsp;&nbsp;<span class="kw">public</span> <span class="mc"><span class="fn">render</span></span>() {{</div>
        <div>&nbsp;&nbsp;&nbsp;&nbsp;<span class="kw">this</span>.<span class="mc"><span class="fn">render</span></span>();</div>
        <div>&nbsp;&nbsp;}}</div>
        <div>}}</div>
      </div>
      <div class="math-box">
        ∫<sub>−∞</sub><sup>∞</sup> e<sup>−αx²</sup> dx = √(π / α)
      </div>
      <div style="margin:6px 24px 6px 86px;padding:12px 16px;border-radius:12px;background:rgba(255,255,255,0.04);font-size:14px;color:#94A3B8;line-height:1.6;" {dir_attr}>
        <div style="white-space:nowrap;overflow:hidden;text-overflow:ellipsis;">{_html_esc(copy["code_b1"])}</div>
        <div style="white-space:nowrap;overflow:hidden;text-overflow:ellipsis;">{_html_esc(copy["code_b2"])}</div>
      </div>
    </div>
  </div>
</body>
</html>
"""
    return html, vw, vh, dpr


AUTOFIT_AND_MEASURE_JS = """
(() => {
  // 1. Clamp SVG Mermaid labels cleanly inside node boxes
  document.querySelectorAll('text.mm-txt').forEach(t => {
    const maxW = parseFloat(t.getAttribute('data-maxw') || '100');
    const len = t.getComputedTextLength();
    if (len > maxW) {
      t.setAttribute('textLength', String(maxW));
      t.setAttribute('lengthAdjust', 'spacingAndGlyphs');
    }
  });

  // 2. Auto-fit Header 2-line title & 2-line subtitle inside 352px column
  const hdrTitle = document.getElementById('hdr-title');
  if (hdrTitle) {
    let fs = parseFloat(getComputedStyle(hdrTitle).fontSize);
    const lines = Array.from(hdrTitle.querySelectorAll('.ht-line'));
    while (fs > 24 && lines.some(l => l.scrollWidth > 352)) {
      fs -= 1;
      hdrTitle.style.fontSize = fs + 'px';
    }
  }
  const hdrSub = document.getElementById('hdr-sub');
  if (hdrSub) {
    let fs = parseFloat(getComputedStyle(hdrSub).fontSize);
    const lines = Array.from(hdrSub.querySelectorAll('.hs-line'));
    while (fs > 11 && lines.some(l => l.scrollWidth > 352)) {
      fs -= 0.5;
      hdrSub.style.fontSize = fs + 'px';
    }
  }

  // 3. Auto-fit Search 1-line headline inside 1056px Safe Area width
  const srchHl = document.getElementById('srch-hl');
  if (srchHl) {
    let fs = parseFloat(getComputedStyle(srchHl).fontSize);
    while (fs > 32 && srchHl.scrollWidth > 1056) {
      fs -= 1;
      srchHl.style.fontSize = fs + 'px';
    }
  }

  // 4. Auto-fit Search 3-pills row inside 1060px Safe Area width
  const srchPills = document.getElementById('srch-pills');
  if (srchPills) {
    const pills = Array.from(srchPills.querySelectorAll('.v-pill'));
    let fs = pills.length ? parseFloat(getComputedStyle(pills[0]).fontSize) : 20.5;
    let padX = 22;
    while (fs > 12.5 && srchPills.scrollWidth > 1060) {
      fs -= 0.5;
      padX = Math.max(12, padX - 0.8);
      pills.forEach(p => {
        p.style.fontSize = fs + 'px';
        p.style.paddingLeft = padX + 'px';
        p.style.paddingRight = padX + 'px';
      });
    }
  }

  // 5. Auto-fit center memo.txt lines so zero text truncates unnecessarily
  const heroEd = document.querySelector('.hero-ed');
  if (heroEd) {
    let fs = parseFloat(getComputedStyle(heroEd).fontSize);
    const rows = Array.from(heroEd.querySelectorAll('.rt'));
    while (fs > 15 && rows.some(r => r.scrollWidth > r.clientWidth + 2)) {
      fs -= 0.5;
      heroEd.style.fontSize = fs + 'px';
    }
  }
  const memoLines = document.querySelector('.memo-lines');
  if (memoLines) {
    let fs = parseFloat(getComputedStyle(memoLines).fontSize);
    const rows = Array.from(memoLines.querySelectorAll('.ml-txt'));
    while (fs > 10.5 && rows.some(r => r.scrollWidth > r.clientWidth + 2)) {
      fs -= 0.4;
      memoLines.style.fontSize = fs + 'px';
    }
  }

  const safeEl = document.getElementById('safe-copy');
  if (!safeEl) return null;
  const r = safeEl.getBoundingClientRect();
  return { left: r.left, top: r.top, right: r.right, bottom: r.bottom, width: r.width, height: r.height };
})()
"""


def _run_creative_tab_worker(
    ws_url: str,
    chunk: list[tuple[str, str, Path, str, int, int, int]],
    work_dir: Path,
) -> list[tuple[str, str, Path, dict]]:
    results = []
    cdp = smr.SimpleCDP(ws_url)
    try:
        cdp.call("Page.enable")
        last_metrics = None
        for prefix, kind, out_p, html, vw, vh, dpr in chunk:
            html_path = work_dir / f"{kind}_{prefix}.html"
            html_path.write_text(html, encoding="utf-8")
            cur_metrics = (vw, vh, dpr)
            if cur_metrics != last_metrics:
                cdp.call(
                    "Emulation.setDeviceMetricsOverride",
                    {"width": vw, "height": vh, "deviceScaleFactor": dpr, "mobile": False},
                )
                last_metrics = cur_metrics

            cdp.call("Page.navigate", {"url": html_path.as_uri()})
            for _ in range(80):
                try:
                    ev = cdp.call(
                        "Runtime.evaluate",
                        {
                            "expression": "document.readyState === 'complete' ? document.fonts.ready.then(() => true) : false",
                            "awaitPromise": True,
                            "returnByValue": True,
                        },
                    )
                    if ev.get("result", {}).get("value") is True:
                        break
                except RuntimeError:
                    pass
                time.sleep(0.03)

            fit_ev = cdp.call(
                "Runtime.evaluate",
                {"expression": AUTOFIT_AND_MEASURE_JS, "returnByValue": True},
            )
            bbox = fit_ev.get("result", {}).get("value") or {}
            time.sleep(0.04)

            if kind == "header":
                assert bbox.get("left", 0) >= 548.0 and bbox.get("right", 9999) <= 1372.0, f"[{prefix}/header] X safe area violation: {bbox}"
                assert bbox.get("top", 0) >= 246.0 and bbox.get("bottom", 9999) <= 577.5, f"[{prefix}/header] Y safe area violation: {bbox}"
            else:
                assert bbox.get("left", 0) >= 417.5 and bbox.get("right", 9999) <= 1502.5, f"[{prefix}/search] X safe area violation: {bbox}"
                assert bbox.get("top", 0) >= 382.0 and bbox.get("bottom", 9999) <= 898.0, f"[{prefix}/search] Y safe area violation: {bbox}"

            shot = cdp.call(
                "Page.captureScreenshot",
                {
                    "format": "png",
                    "captureBeyondViewport": False,
                    "clip": {"x": 0, "y": 0, "width": vw, "height": vh, "scale": 1},
                },
            )
            png_bytes = base64.b64decode(shot["data"])
            out_p.parent.mkdir(parents=True, exist_ok=True)
            exp = (vw * dpr, vh * dpr)
            with Image.open(io.BytesIO(png_bytes)) as im:
                assert im.size == exp, f"{out_p.name}: got {im.size}, expected {exp}"
                rgb = im.convert("RGB")
                rgb.save(out_p, format="PNG")
            with Image.open(out_p) as vim:
                assert vim.mode == "RGB" and vim.size == exp
            results.append((prefix, kind, out_p, bbox))
    finally:
        cdp.close()
    return results


def render_creative_batch(prefixes: list[str], out_dir: Path, workers: int = 4) -> dict[tuple[str, str], Path]:
    """Render Proposal A 4K Header (3840x1646) and Search (3840x2560) RGB PNGs using a single browser + multi-tab CDP."""
    icon_uri = get_miu_clear_icon_uri()
    browser_exe = smr.find_headless_browser()
    work_dir = Path(tempfile.gettempdir()) / f"miu_creative_batch_{os.getpid()}"
    work_dir.mkdir(parents=True, exist_ok=True)

    jobs: list[tuple[str, str, Path, str, int, int, int]] = []
    for pfx in prefixes:
        h_html, h_vw, h_vh, h_dpr = build_prop_a_header_html(pfx, icon_uri)
        s_html, s_vw, s_vh, s_dpr = build_prop_a_search_html(pfx, icon_uri)
        jobs.append((pfx, "header", out_dir / f"header_{pfx}_3840x1646.png", h_html, h_vw, h_vh, h_dpr))
        jobs.append((pfx, "search", out_dir / f"search_{pfx}_3840x2560.png", s_html, s_vw, s_vh, s_dpr))

    port = smr._find_free_port()
    profile_dir = work_dir / f"browser_profile_{port}"
    profile_dir.mkdir(parents=True, exist_ok=True)
    err_log_path = work_dir / f"browser_stderr_{port}.log"

    cmd = [
        browser_exe,
        "--headless=new",
        f"--remote-debugging-port={port}",
        "--remote-allow-origins=*",
        f"--user-data-dir={profile_dir}",
        "--disable-gpu",
        "--hide-scrollbars",
        "--no-first-run",
        "--no-default-browser-check",
        "--disable-dev-shm-usage",
        "--allow-file-access-from-files",
    ]
    if os.name != "nt":
        cmd.extend(["--no-sandbox", "--disable-setuid-sandbox"])
    cmd.append("about:blank")

    err_f = open(err_log_path, "wb")
    proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=err_f)
    rendered: dict[tuple[str, str], Path] = {}
    try:
        root_ws = None
        for _ in range(100):
            time.sleep(0.15)
            try:
                raw = urllib.request.urlopen(f"http://127.0.0.1:{port}/json/list", timeout=2).read()
                for p in json.loads(raw.decode("utf-8")):
                    if p.get("type") == "page" and p.get("webSocketDebuggerUrl"):
                        root_ws = p["webSocketDebuggerUrl"]
                        break
                if root_ws:
                    break
            except Exception:
                if proc.poll() is not None:
                    break
        if not root_ws:
            err_f.flush()
            stderr_txt = err_log_path.read_text(encoding="utf-8", errors="replace")[-1200:]
            raise RuntimeError(
                f"Failed to connect to headless browser ({browser_exe}) on port {port} "
                f"(exit={proc.poll()}): {stderr_txt}"
            )

        n_workers = max(1, min(workers, len(jobs)))
        worker_ws_urls = [root_ws]
        if n_workers > 1:
            ctrl = smr.SimpleCDP(root_ws)
            try:
                for _ in range(n_workers - 1):
                    res = ctrl.call("Target.createTarget", {"url": "about:blank"})
                    tid = res["targetId"]
                    worker_ws_urls.append(f"ws://127.0.0.1:{port}/devtools/page/{tid}")
            finally:
                ctrl.close()

        chunks = [jobs[i::n_workers] for i in range(n_workers)]
        with ThreadPoolExecutor(max_workers=n_workers) as pool:
            futs = [
                pool.submit(_run_creative_tab_worker, worker_ws_urls[idx], ch, work_dir)
                for idx, ch in enumerate(chunks)
                if ch
            ]
            for f in as_completed(futs):
                for pfx, kind, out_p, _bbox in f.result():
                    rendered[(pfx, kind)] = out_p
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=3)
        except Exception:
            proc.kill()
        err_f.close()
    return rendered


# ============================================================================
# App Store Connect App Asset Library Synchronizer
# (PRODUCT_PAGE_HEADER_ASSET & APP_STORE_SEARCH_RESULTS_ASSET)
# ============================================================================

def get_app_asset_library_id(app_id: str) -> str:
    """Fetch the per-app AppAssetLibrary ID via GET /v1/apps/{app_id}/assetLibrary (with fallbacks)."""
    for url in (
        f"{BASE_URL}/apps/{app_id}/assetLibrary",
        f"{BASE_URL}/apps/{app_id}/appAssetLibrary",
        f"{BASE_URL}/appAssetLibraries?filter[app]={app_id}",
    ):
        r = ass.api_request("GET", url)
        if r.status_code == 200:
            data = r.json().get("data")
            if isinstance(data, dict) and data.get("id"):
                return data["id"]
            if isinstance(data, list) and data and data[0].get("id"):
                return data[0]["id"]

    for url in (f"{BASE_URL}/apps/{app_id}?include=assetLibrary", f"{BASE_URL}/apps/{app_id}"):
        r2 = ass.api_request("GET", url)
        if r2.status_code == 200:
            js2 = r2.json()
            for inc in js2.get("included", []):
                if "AssetLibrar" in (inc.get("type") or "") and inc.get("id"):
                    return inc["id"]
            rels = (js2.get("data") or {}).get("relationships", {})
            for k, v in rels.items():
                if "asset" in k.lower() or "librar" in k.lower():
                    rel_data = (v or {}).get("data")
                    if isinstance(rel_data, dict) and rel_data.get("id"):
                        return rel_data["id"]
                    rel_link = ((v or {}).get("links") or {}).get("related")
                    if rel_link:
                        r3 = ass.api_request("GET", rel_link)
                        if r3.status_code == 200 and (r3.json().get("data") or {}).get("id"):
                            return r3.json()["data"]["id"]
            raise RuntimeError(f"Could not find assetLibrary on app {app_id}. Available relationships: {sorted(rels.keys())}")
    raise RuntimeError(f"Failed to query app {app_id} for assetLibrary: HTTP {r2.status_code} {r2.text[:300]}")


def inspect_asset_library_ref_data() -> dict:
    """Fetch dynamic /v1/appAssetLibraryRefData to inspect valid categories, placementTypes, and placementGroups."""
    r = ass.api_request("GET", f"{BASE_URL}/appAssetLibraryRefData")
    if r.status_code != 200:
        print(f"[RefData] Note: GET /appAssetLibraryRefData returned HTTP {r.status_code}: {r.text[:240]}")
        return {}
    body = r.json()
    data_list = body.get("data") or []
    if data_list and isinstance(data_list, list):
        attrs = data_list[0].get("attributes") or {}
        print(f"[RefData] Top-level attribute keys: {sorted(attrs.keys())}")
        for feat in attrs.get("features") or []:
            if feat.get("featureId") == "APP_STORE_VERSIONS":
                for pol in feat.get("placementPolicies") or []:
                    print(f"[RefData] APP_STORE_VERSIONS policy: {json.dumps(pol, ensure_ascii=False)}")
        for k, v in attrs.items():
            if k != "features":
                s = json.dumps(v, ensure_ascii=False)
                print(f"[RefData] attrs[{k!r}] ({len(s)} chars): {s[:900]}")
    return body


def list_existing_library_images(lib_id: str) -> dict[str, dict]:
    """Return {fileName_or_referenceName: image_resource_dict} for reusable COMPLETE/APPROVED images in the library."""
    by_key: dict[str, dict] = {}
    next_url = f"{BASE_URL}/appAssetLibraries/{lib_id}/images?limit=200"
    pages = 0
    while next_url and pages < 20:
        pages += 1
        r = ass.api_request("GET", next_url)
        if r.status_code != 200:
            break
        js = r.json()
        for item in js.get("data", []):
            attrs = item.get("attributes", {})
            st = attrs.get("state") or (attrs.get("assetDeliveryState") or {}).get("state") or ""
            if st in ("FAILED", "REJECTED", "ARCHIVED", "AWAITING_UPLOAD"):
                continue
            fn = attrs.get("fileName")
            rn = attrs.get("referenceName")
            if fn:
                by_key[fn] = item
            if rn:
                by_key[rn] = item
        next_url = (js.get("links") or {}).get("next")
    return by_key


def _extract_image_state(item: dict) -> tuple[str, list]:
    attrs = item.get("attributes", {})
    st = attrs.get("state") or ""
    ads = attrs.get("assetDeliveryState") or {}
    if not st and isinstance(ads, dict):
        st = ads.get("state") or ""
    errs = attrs.get("errors") or (ads.get("errors") if isinstance(ads, dict) else None) or []
    return st, errs


READY_IMAGE_STATES = {
    "COMPLETE",
    "PREPARE_FOR_SUBMISSION",
    "READY_FOR_REVIEW",
    "WAITING_FOR_REVIEW",
    "IN_REVIEW",
    "ACCEPTED",
    "APPROVED",
}


def upload_library_image(lib_id: str, file_path: Path, ref_name: str, preferred_categories: list[str]) -> str:
    """Reserve, PUT binary chunks, PATCH uploaded=True, and poll until processed in App Asset Library."""
    import requests

    file_bytes = file_path.read_bytes()
    file_size = len(file_bytes)
    sha8 = hashlib.sha256(file_bytes).hexdigest()[:8]
    remote_fname = f"{file_path.stem}_{sha8}{file_path.suffix}"

    res_data = None
    last_err = ""
    for cat in preferred_categories:
        attrs = {
            "fileName": remote_fname,
            "fileSize": file_size,
            "referenceName": ref_name,
        }
        if cat:
            attrs["category"] = cat
        payload = {
            "data": {
                "type": "appAssetLibraryImages",
                "attributes": attrs,
                "relationships": {
                    "assetLibrary": {
                        "data": {
                            "type": "appAssetLibraries",
                            "id": lib_id,
                        }
                    }
                },
            }
        }
        r_res = ass.api_request("POST", f"{BASE_URL}/appAssetLibraryImages", json_data=payload)
        if r_res.status_code in (200, 201):
            res_data = r_res.json()["data"]
            if cat != preferred_categories[0]:
                preferred_categories.remove(cat)
                preferred_categories.insert(0, cat)
            break
        last_err = f"cat={cat!r} -> HTTP {r_res.status_code}: {r_res.text[:300]}"
    if not res_data:
        raise RuntimeError(f"Failed to reserve appAssetLibraryImage for {file_path.name}: {last_err}")

    img_id = res_data["id"]
    upload_ops = res_data.get("attributes", {}).get("uploadOperations", [])
    for op in upload_ops:
        op_method = op.get("method", "PUT")
        op_url = op["url"]
        offset = op.get("offset", 0)
        length = op.get("length", file_size)
        chunk = file_bytes[offset : offset + length]
        op_headers = {h["name"]: h["value"] for h in op.get("requestHeaders", [])}
        for attempt in range(4):
            put_r = requests.request(op_method, op_url, headers=op_headers, data=chunk, timeout=120)
            if put_r.status_code in (200, 201, 204):
                break
            time.sleep(1.5 * (attempt + 1))
        else:
            raise RuntimeError(f"Chunk PUT failed for {remote_fname}: HTTP {put_r.status_code}")

    commit_payload = {
        "data": {
            "type": "appAssetLibraryImages",
            "id": img_id,
            "attributes": {"uploaded": True},
        }
    }
    r_com = ass.api_request("PATCH", f"{BASE_URL}/appAssetLibraryImages/{img_id}", json_data=commit_payload)
    if r_com.status_code not in (200, 201):
        # Fallback with sourceFileChecksum if ever requested
        md5_hex = hashlib.md5(file_bytes).hexdigest()
        commit_payload["data"]["attributes"]["sourceFileChecksum"] = md5_hex
        r_com = ass.api_request("PATCH", f"{BASE_URL}/appAssetLibraryImages/{img_id}", json_data=commit_payload)
        if r_com.status_code not in (200, 201):
            raise RuntimeError(f"Commit failed for appAssetLibraryImage {img_id}: HTTP {r_com.status_code} {r_com.text[:300]}")

    for _ in range(45):
        r_chk = ass.api_request("GET", f"{BASE_URL}/appAssetLibraryImages/{img_id}")
        if r_chk.status_code == 200:
            st, errs = _extract_image_state(r_chk.json().get("data", {}))
            if st == "FAILED" or errs:
                raise RuntimeError(f"Asset validation FAILED for {remote_fname} ({img_id}): state={st}, errors={errs}")
            if st in READY_IMAGE_STATES:
                return img_id
        time.sleep(2.0)

    return img_id


def get_localization_placements(loc_id: str) -> list[dict]:
    """Fetch existing appAssetLibraryPlacements attached to an appStoreVersionLocalization."""
    for url in (
        f"{BASE_URL}/appStoreVersionLocalizations/{loc_id}/placements?include=image&limit=200",
        f"{BASE_URL}/appStoreVersionLocalizations/{loc_id}/appAssetLibraryPlacements?include=image&limit=200",
    ):
        r = ass.api_request("GET", url)
        if r.status_code == 200:
            return r.json().get("data", [])

    # Fallback via relationships/placements
    r_rel = ass.api_request("GET", f"{BASE_URL}/appStoreVersionLocalizations/{loc_id}/relationships/placements?limit=200")
    if r_rel.status_code == 200:
        out = []
        for ref in r_rel.json().get("data", []):
            pid = ref.get("id")
            if pid:
                rp = ass.api_request("GET", f"{BASE_URL}/appAssetLibraryPlacements/{pid}?include=image")
                if rp.status_code == 200 and rp.json().get("data"):
                    out.append(rp.json()["data"])
        return out
    return []


def sync_single_placement(
    loc_id: str,
    locale: str,
    placement_type: str,
    image_id: str,
    existing_placements: list[dict],
    placement_group_candidates: list[str | None],
) -> tuple[bool, str]:
    """Ensure (loc_id, placement_type) points to image_id, deleting stale placements of the same placementType."""
    already_matched = False
    for pl in existing_placements:
        pt = (pl.get("attributes") or {}).get("placementType")
        if pt != placement_type:
            continue
        cur_img_id = (((pl.get("relationships") or {}).get("image") or {}).get("data") or {}).get("id")
        if cur_img_id == image_id and not already_matched:
            already_matched = True
        else:
            ass.api_request("DELETE", f"{BASE_URL}/appAssetLibraryPlacements/{pl['id']}")

    if already_matched:
        return True, f"[{locale}/{placement_type}] Already placed image {image_id}"

    last_err = ""
    for pg in placement_group_candidates:
        attrs: dict = {"placementType": placement_type}
        if pg is not None:
            attrs["placementGroup"] = pg
        payload = {
            "data": {
                "type": "appAssetLibraryPlacements",
                "attributes": attrs,
                "relationships": {
                    "image": {
                        "data": {
                            "type": "appAssetLibraryImages",
                            "id": image_id,
                        }
                    },
                    "appStoreVersionLocalization": {
                        "data": {
                            "type": "appStoreVersionLocalizations",
                            "id": loc_id,
                        }
                    },
                },
            }
        }
        r_post = ass.api_request("POST", f"{BASE_URL}/appAssetLibraryPlacements", json_data=payload)
        if r_post.status_code in (200, 201):
            pid = r_post.json()["data"]["id"]
            if pg != placement_group_candidates[0]:
                placement_group_candidates.remove(pg)
                placement_group_candidates.insert(0, pg)
            return True, f"[{locale}/{placement_type}] Placed image {image_id} -> placement {pid} (group={pg!r})"
        last_err = f"group={pg!r} -> HTTP {r_post.status_code}: {r_post.text[:320]}"

    return False, f"[{locale}/{placement_type}] Placement failed: {last_err}"


def _derive_candidates_from_ref_data(
    ref_data: dict,
) -> tuple[list[str | None], str, str, dict[str, list[str | None]]]:
    """
    Inspect /v1/appAssetLibraryRefData to extract exact:
      - category candidates
      - header_placement_type & search_placement_type
      - exact groupIds (placementGroup) per placementType under APP_STORE_VERSIONS
    """
    raw = json.dumps(ref_data) if ref_data else ""
    cats: list[str | None] = []
    for c in re.findall(r'"category(?:Id)?"\s*:\s*"([A-Z0-9_]+)"', raw):
        if c not in cats:
            cats.append(c)
    for c in ("CREATIVE_ASSETS", "APP_SCREENSHOTS_AND_PREVIEWS", "MARKETING_ASSETS", "PRODUCT_PAGE_ASSETS"):
        if c in raw and c not in cats:
            cats.append(c)
    for c in ("APP_SCREENSHOTS_AND_PREVIEWS", "CREATIVE_ASSETS", None):
        if c not in cats:
            cats.append(c)

    hdr_pt = "PRODUCT_PAGE_HEADER_ASSET"
    srch_pt = "APP_STORE_SEARCH_RESULTS_ASSET"
    policy_groups: dict[str, list[str | None]] = {}

    data_list = (ref_data or {}).get("data") or []
    if data_list and isinstance(data_list, list):
        attrs = data_list[0].get("attributes") or {}
        for feat in attrs.get("features") or []:
            if feat.get("featureId") != "APP_STORE_VERSIONS":
                continue
            for pol in feat.get("placementPolicies") or []:
                pt = pol.get("placementType") or ""
                if not pt:
                    continue
                gids: list[str | None] = []
                for gl in pol.get("groupLimits") or []:
                    for gid in gl.get("groupIds") or []:
                        if gid not in gids:
                            gids.append(gid)
                if not gids:
                    gids.append(None)
                policy_groups[pt] = gids
                if "HEADER" in pt and "IMESSAGE" not in pt:
                    hdr_pt = pt
                elif "SEARCH" in pt and "IMESSAGE" not in pt:
                    srch_pt = pt

    pg_by_type: dict[str, list[str | None]] = {}
    for pt in (hdr_pt, srch_pt):
        cands: list[str | None] = list(policy_groups.get(pt, []))
        for fallback in (None, "DEFAULT_PROFILE"):
            if fallback not in cands:
                cands.append(fallback)
        pg_by_type[pt] = cands

    print(f"[RefData] Resolved header_pt={hdr_pt!r} groups={pg_by_type[hdr_pt]}, search_pt={srch_pt!r} groups={pg_by_type[srch_pt]}, categories={cats}")
    return cats, hdr_pt, srch_pt, pg_by_type


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--local-test", action="store_true", help="Render ja & en locally without uploading")
    parser.add_argument("--local-all", action="store_true", help="Render all 28 ASC languages locally without uploading")
    parser.add_argument("--platform", default="ios", choices=["ios", "macos", "all"], help="Target App Store platform")
    parser.add_argument("--out-dir", default=str(REPO_ROOT / "build_creative_assets"), help="Output directory for 4K PNGs")
    parser.add_argument("--no-resubmit", action="store_true", help="Do not auto-resubmit if unlocked from review")
    args = parser.parse_args()

    out_dir = Path(args.out_dir)
    asc_28_prefixes = sorted(set(ass.ASC_LOCALE_TO_PREFIX.values()))

    if args.local_test or args.local_all:
        pfxs = asc_28_prefixes if args.local_all else ["ja", "en"]
        print(f"=== Local 4K Creative Asset Render ({len(pfxs)} languages × 2 placements) -> {out_dir} ===")
        t0 = time.time()
        rendered = render_creative_batch(pfxs, out_dir, workers=4)
        print(f"[OK] Rendered & Safe-Area verified {len(rendered)} 4K RGB PNGs in {time.time() - t0:.2f}s")
        return

    print("=== App Store Connect 'Header and Search Results' (Proposal A) Synchronizer for miu ===")
    req_plats = ["IOS"] if args.platform == "ios" else (["MAC_OS"] if args.platform == "macos" else ["IOS", "MAC_OS"])
    app_id, targets = ass.get_app_and_editable_versions(req_plats)
    print(f"Found App ID: {app_id}, Target Versions: {targets}")
    if not targets:
        raise RuntimeError(f"No editable App Store versions found for {req_plats}!")

    lib_id = get_app_asset_library_id(app_id)
    print(f"Found App Asset Library ID: {lib_id}")
    ref_data = inspect_asset_library_ref_data()
    preferred_categories, hdr_pt, srch_pt, pg_by_type = _derive_candidates_from_ref_data(ref_data)

    for plat, version_id, version_str, init_state in targets:
        print(f"\n================ {plat} v{version_str} (ID: {version_id}, state: {init_state}) ================")
        was_submitted = False
        cur_state = init_state
        if init_state == "IN_REVIEW":
            cur_state, was_submitted = ass.unlock_version_for_screenshots(app_id, plat, version_id, version_str, init_state)

        r_locs = ass.api_request("GET", f"{BASE_URL}/appStoreVersions/{version_id}/appStoreVersionLocalizations?limit=200")
        if r_locs.status_code != 200:
            raise RuntimeError(f"[{plat}] Failed to fetch localizations: HTTP {r_locs.status_code} {r_locs.text[:300]}")
        existing_locs = {
            loc.get("attributes", {}).get("locale"): loc["id"]
            for loc in r_locs.json().get("data", [])
        }
        needed_prefixes = sorted(set(ass.ASC_LOCALE_TO_PREFIX.get(loc, "en") for loc in existing_locs))
        print(f"[{plat}] Rendering {len(needed_prefixes)} languages × [Header 3840x1646, Search 3840x2560]...")
        t_ren = time.time()
        rendered_map = render_creative_batch(needed_prefixes, out_dir, workers=4)
        print(f"[{plat}] Rendered {len(rendered_map)} 4K RGB PNGs in {time.time() - t_ren:.1f}s.")

        # Reuse or upload each unique localized image once into App Asset Library
        existing_lib_imgs = list_existing_library_images(lib_id)
        print(f"[Library] Found {len(existing_lib_imgs)} existing indexed entries in App Asset Library.")

        image_ids: dict[tuple[str, str], str] = {}
        # Probe first upload sequentially so preferred_categories locks in cleanly before parallel uploads
        upload_items = []
        for pfx in needed_prefixes:
            for kind, label in (("header", "Header"), ("search", "Search")):
                fp = rendered_map[(pfx, kind)]
                sha8 = hashlib.sha256(fp.read_bytes()).hexdigest()[:8]
                ref_name = f"miu PropA {label} {pfx} {sha8}"
                remote_fname = f"{fp.stem}_{sha8}{fp.suffix}"
                reused = existing_lib_imgs.get(ref_name) or existing_lib_imgs.get(remote_fname)
                if reused and reused.get("id"):
                    image_ids[(pfx, kind)] = reused["id"]
                    print(f"  [REUSE] {ref_name} -> {reused['id']}")
                else:
                    upload_items.append((pfx, kind, fp, ref_name))

        if upload_items:
            first_pfx, first_kind, first_fp, first_ref = upload_items[0]
            first_id = upload_library_image(lib_id, first_fp, first_ref, preferred_categories)
            image_ids[(first_pfx, first_kind)] = first_id
            print(f"  [UPLOADED] {first_ref} -> {first_id} (category={preferred_categories[0]!r})", flush=True)

            if len(upload_items) > 1:
                locked_cats = list(preferred_categories)
                with ThreadPoolExecutor(max_workers=4) as up_pool:
                    fut_map = {
                        up_pool.submit(upload_library_image, lib_id, fp, ref_name, list(locked_cats)): (pfx, kind, ref_name)
                        for (pfx, kind, fp, ref_name) in upload_items[1:]
                    }
                    for fut in as_completed(fut_map):
                        pfx, kind, ref_name = fut_map[fut]
                        iid = fut.result()
                        image_ids[(pfx, kind)] = iid
                        print(f"  [UPLOADED] {ref_name} -> {iid}", flush=True)

        # Probe first placement on 'ja' (or first locale) to lock placementGroup & check WAITING_FOR_REVIEW state
        probe_locale = "ja" if "ja" in existing_locs else next(iter(existing_locs.keys()))
        probe_loc_id = existing_locs[probe_locale]
        probe_pfx = ass.ASC_LOCALE_TO_PREFIX.get(probe_locale, "en")
        probe_existing = get_localization_placements(probe_loc_id)
        for pt, kind in ((hdr_pt, "header"), (srch_pt, "search")):
            ok_p, msg_p = sync_single_placement(
                probe_loc_id, probe_locale, pt, image_ids[(probe_pfx, kind)], probe_existing, pg_by_type[pt]
            )
            print(f"  [PROBE-PLACE] {msg_p}", flush=True)
            if not ok_p and cur_state == "WAITING_FOR_REVIEW" and ("409" in msg_p or "STATE_ERROR" in msg_p):
                print(f"[{plat}] WAITING_FOR_REVIEW locked placement edits; unlocking reviewSubmission...")
                cur_state, was_submitted = ass.unlock_version_for_screenshots(app_id, plat, version_id, version_str, cur_state)
                probe_existing = get_localization_placements(probe_loc_id)
                ok_p, msg_p = sync_single_placement(
                    probe_loc_id, probe_locale, pt, image_ids[(probe_pfx, kind)], probe_existing, pg_by_type[pt]
                )
                print(f"  [PROBE-RETRY] {msg_p}", flush=True)
            if not ok_p:
                raise RuntimeError(f"[{plat}] Probe placement failed on {probe_locale}: {msg_p}")

        # Now apply placements across all 34 localizations in parallel
        def _sync_locale_both(locale_and_id: tuple[str, str]) -> list[tuple[bool, str]]:
            loc_code, lid = locale_and_id
            pfx = ass.ASC_LOCALE_TO_PREFIX.get(loc_code, "en")
            cur_pls = get_localization_placements(lid)
            res = []
            for pt, kind in ((hdr_pt, "header"), (srch_pt, "search")):
                ok_i, msg_i = sync_single_placement(
                    lid, loc_code, pt, image_ids[(pfx, kind)], cur_pls, list(pg_by_type[pt])
                )
                res.append((ok_i, msg_i))
            return res

        ok_places = 0
        fail_places = 0
        with ThreadPoolExecutor(max_workers=6) as pl_pool:
            futs = [pl_pool.submit(_sync_locale_both, item) for item in sorted(existing_locs.items())]
            for fut in as_completed(futs):
                for ok_i, msg_i in fut.result():
                    if ok_i:
                        ok_places += 1
                        print(f"  [OK] {msg_i}", flush=True)
                    else:
                        fail_places += 1
                        print(f"  [ERR] {msg_i}", flush=True)

        print(f"[{plat}] Placement Summary: {ok_places}/{len(existing_locs) * 2} succeeded, {fail_places} failed.")
        if fail_places > 0:
            raise RuntimeError(f"[{plat}] {fail_places} creative asset placement(s) failed!")

        # Final read-back verification across all localizations
        verified_hdr = 0
        verified_srch = 0
        with ThreadPoolExecutor(max_workers=6) as v_pool:
            v_map = {v_pool.submit(get_localization_placements, lid): loc for loc, lid in existing_locs.items()}
            for fut in as_completed(v_map):
                pls = fut.result()
                pts = {(p.get("attributes") or {}).get("placementType") for p in pls}
                if hdr_pt in pts:
                    verified_hdr += 1
                if srch_pt in pts:
                    verified_srch += 1
        print(
            f"[{plat}] [VERIFIED] Header: {verified_hdr}/{len(existing_locs)} locales, "
            f"Search Results: {verified_srch}/{len(existing_locs)} locales active on v{version_str}!"
        )
        if verified_hdr != len(existing_locs) or verified_srch != len(existing_locs):
            raise RuntimeError(
                f"[{plat}] Verification count mismatch: Header={verified_hdr}, Search={verified_srch}, expected={len(existing_locs)}"
            )

        if was_submitted and not args.no_resubmit:
            ass.resubmit_version_for_review(app_id, plat, version_id, version_str)


if __name__ == "__main__":
    main()
