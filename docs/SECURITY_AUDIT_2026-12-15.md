# تدقيق أمني — OpenVSRO Source

- التاريخ: 2026-12-15
- النطاق: `D:\Workplace\Silkroad\OpenVSRO\Source`
- الحجم المقاس: 4,872 ملف مصدر (`.cpp/.h/.c/.inl`)، ~1,069,092 سطر
  (بدون `toolchain/` و`build/`: 4,340 ملف، ~1,052,358 سطر)
- الطريقة: مسح آلي لكل الملفات (أنماط خطيرة) + قراءة يدوية للمسارات الحرجة
  (شبكة، SQL، فك ضغط، parsers ملفات). المسح الآلي وحده لا يثبت الاستغلال،
  والبنود أدناه مؤكدة بقراءة الكود إلا ما ذُكر غير ذلك.

**الخلاصة: لا يمكن ضمان «لا توجد أي ثغرة في أي ملف».** وُجدت ثغرات مؤكدة
قابلة للاستغلال من مدخلات غير موثوقة (عميل/حزمة/ملف)، إلى جانب أجزاء سليمة
محدودة بشكل صحيح. التفاصيل بالأدلة أدناه، مرتبة بالخطورة.

---

## حرجة (قابلة للاستغلال عن بُعد / من عميل)

### 1. حدود الذاكرة معتمدة على assert لا يفعل شيئاً في Release
- `JMX_Library\BSLib\BSDebug.h:49-56` — في وضع `BS_NO_ASSERT_FAIL` الدالة فارغة،
  وفي Release العادي «تفعل لا شيء إلا dump عند ضبط متغير». لا ترمي ولا توقف.
- `JMX_Library\BSNet\Msg.cpp:96-101` — `CMsg::PtrAt` يتحقق بـ `BSAssertFail()`
  فقط ثم يرجع المؤشر على أي حال. أي offset خارج السعة = قراءة/كتابة خارج البفر.
- 5,071 استدعاء `BSAssertFail` في 425 ملف (نمط المشروع كله).
- الإصلاح: جعل فحوص الحدود ترمي/تفصل الجلسة فعلياً في كل البناءات، وعدم
  الاعتماد على assert للحماية.

### 2. حقن SQL عبر `ExecuteFormat` (تنسيق نصي، ليس معاملات ممررة)
- `JMX_Library\BSLib\DB\DBQuery.cpp:294-310` — `ExecuteFormat` يبني نص SQL
  بـ `_vsnprintf_s` في بفر 0x2800 ثم ينفّذه. عند الامتلاء/الاقتطاع (n<0)
  يكتفي بـ assert (لا شيء) ثم **ينفّذ النص المقتطع على أي حال**.
  لا توجد أي `SQLBindParameter` في هذا المسار (المعاملات موجودة فقط في
  مسار آخر `Database.cpp:512` غير مستخدم هنا).
- 98 استدعاء `ExecuteFormat`، منها 70 بصيغة `%s/%d` داخل نص SQL،
  في 14 ملف. أمثلة خام بدون اقتباس (تأكدت بالقراءة):
  - `JMX_CommonServers\GlobalManager\GlobalManagerJobs.cpp:156`
    `exec _CheckCharName %d,'%s',...` بـ `m_strName.c_str()` خام — إدخال عميل.
  - `SilkroadOnline\Server\SR_ShardManager\CharDataEditor.cpp:321,1006` و
    `AdminQueryJobs.cpp:123` و`AQStatementJobs.cpp:37` —
    `ExecuteFormat("%s", m_strQuery)` ينفّذ نص SQL كاملاً قادماً من الباني.
  - `JMX_CommonServers\GlobalManager\CASJobs.cpp:289` — نفس النمط مع `m_strSql`.
- مسار آخر سليم جزئياً: `SqlQuoted` / `EscapeSqlQuotes` (مثلاً
  `ServiceManagerJobs.cpp:155`، `CertifyDB.cpp:38`) يضاعف `'` فقط.
  هذا يحمي من كسر الاقتباس في T-SQL بشرط استخدامه في **كل** المواضع —
  وهو غير مطبق في المواضع الخام أعلاه. كما أنه لا يعالج أي سياق آخر.
- الإصلاح: معاملات ممررة (`SQLBindParameter`) لكل القيم النصية،
  وإلغاء/إغلاق مسار `ExecuteFormat("%s", ...)` كاملاً، ومنع التنفيذ بعد الاقتطاع.

### 3. فك ضغط بلا حد — تخصيص من طول مهاجم (zip bomb / إنهاك ذاكرة)
- `Common\Framework\FileTransMgrFM.cpp:13-19`:
  ```cpp
  uLongf dwLen = *pSrc;                                  // أول DWORD من البيانات الواردة
  Bytef* pDst = (Bytef*)operator new(dwLen);             // تخصيص بلا سقف
  uncompress(pDst, &dwLen, pSrc+1, pFile->m_dwSize - 4)  // underflow إذا m_dwSize < 4
  ```
  بايتات قادمة من الشبكة (ملف باتش). الحجم المعلن غير مفحوص ضد حد معقول،
  و`m_dwSize - 4` يلتف إذا كان الحجم أصغر من 4.
- الإصلاح: حد أقصى صريح للحجم المفكوك، فحص `m_dwSize >= 4`، معالجة فشل التخصيص.

### 4. `MassiveMsg`: عدد أجزاء من المهاجم بلا سقف (Memory exhaustion)
- `Common\Framework\MassiveMsg.cpp:209-231` — `SetRecvHeader(wPartCount)`
  يخزّن قيمة WORD من الحزمة (حتى 65,535)، و`AddRecvPart` يضيف `CMsg`
  لكل جزء دون أي سقف إجمالي. العميل يرسل 65k جزء فيجبر السيرفر على
  تخصيصها كلها. التحقق الوحيد assert (لا شيء في Release).
- `BeginRead` (`:239`) يصل `m_MsgList[0]` بدون فحص فراغ فعلي.

---

## عالية

### 5. دوال سلاسل غير محدودة في كود المشروع نفسه
أعداد مؤكدة بالمسح (كود المشروع، بدون ThirdParty):
`strcpy` ‏84، `sprintf` ‏67، `strcat` ‏37. أسوأ الملفات:
- `JMX_Library\gfx\GFXFileManager\CPFileManager.cpp` — 26 `strcpy` + 17 `strcat`
- `JMX_CommonServers\...\SR_Scheduler\ScheduleData.cpp` — 20 `sprintf` لبفر
  يمرّره المستدعي (`pszOut`) بلا معرفة حجمه
- `JMX_CommonServers\AgentServer\XTrap4Server\XTrap4Server.cpp` — 15 `sprintf` + `strcpy`
  لبفرات سجل ثابتة
- `JMX_Library\gfx\GFXFileManager\PackPath.cpp:11,36,40` — `strcpy` إلى حقول
  `char[260]` (`SFindPattern.h:11-13`) من أي نمط بطول غير محدود.
  و`SplitFullPath` (`:62-74`) يستخدم `_splitpath/_makepath` المهملة بلا حدود
  إلى بفرات ستاك 256 بايت.
- يقابلها: 392 استخدام آمن (`strcpy_s/sprintf_s/strcat_s`) و`snprintf_s` ‏56 —
  أي أن التحويل أنماط جاهزة، لكنه غير مكتمل.
- ملحوظة: كل `gets()` الخمسة الظاهرة في المسح كانت تعليقات — لا يوجد `gets` فعلي.

### 6. مكتبات ThirdParty قديمة جداً بثغرات معروفة (تفك مدخلات غير موثوقة)
- `ThirdParty\zlib-1.1.4` (2002) — قبل إصلاحات CVE-2003-0107 وغيرها؛
  وفيه `strcpy/strcat/vsprintf` في `gzio.c:108,535,871`.
- `ThirdParty\lua-5.1`، `libvorbis-1.2.0`، `libogg-1.1.3`، `jpeg-6b` —
  إصدارات قديمة تفك ملفات/بيانات خارجية. `libvorbis` فيه 58 `alloca`
  بحجوم من ترويسات الملف (تجاوز ستاك).
- الإصلاح: الترقية لأحدث إصدارات، أو عزلها عن أي مدخل غير موثوق.

### 7. محللات ملفات بلا فحص أطوال/فيض صحيح
- `JMX_Library\gfx\gfxmainframe\Tga.cpp:70,79,109` —
  `new BYTE[m_nHeight * m_nPitch + ...]` فيض `int` قبل التخصيص (أبعاد من
  الترويسة ضرب 16-بت)، قسمة على `m_nWidth` بلا فحص صفر، و`ReadFile` بلا
  فحص قصر القراءة (بيانات غير مهيأة عند ملف مقطوع).
- `JMX_Library\GFXFileManager\JArchiveFm.cpp:191-202` — `ReadString`:
  طول UINT من الملف يمر مباشرة إلى `str.append(nSize)` و`Read(pData, nSize)`
  (تخصيص ضخم DoS، وثقة كاملة ببفر المستدعي). المقابل `TryReadString`
  (`:171`) سليم لأنه ينمو فقط بما هو موجود فعلياً — يُعمَّم هذا النمط.
- `JMX_Library\NavMesh_new\MapLoader.cpp:37`، `RTNavMeshObj.cpp:1607` —
  تخصيص من أحجام ملفات (`nSize+1` بمخاطرة فيض، `dwKeepSize`) بلا سقف.

### 8. استثناءات على حزمة مشوّهة = إسقاط عملية (DoS)
- `CMsg::ReadBytes` و`operator>>` و`Read<T>` ترمي (`Msg.cpp:112-118`,
  `Msg.h:120-145`) عند قراءة قصيرة. التعليق في `Msg.h:34-37` يقرّ بأن
  «لا شيء يمسكها» فتنتهي بـ SEH وإغلاق الجلسة. عميل يرسل حزمة قصيرة
  متكرراً = قتل جلسته على الأقل، وقد يسقط الـ process حسب الـ handler.

---

## متوسطة

### 9. تشفير/عشوائية ضعيفة
- كلمات سر: MD5 بلا ملح (`SMC\WinMain.cpp:146-151` يشتق `szPasswordMD5`
  و`szSSNumber2MD5` بـ MD5 خام؛ وتوقيع Billing بـ MD5 ومفتاح مشترك في الإعدادات).
  MD5 غير صالح اليوم للتخزين أو التوقيع.
- عشوائية: `srand(GetTickCount())` (`ServerFramework\ServerApp.cpp:757`)،
  و529 استدعاء `rand()` في 144 ملف، و6 بذور من `time()`. لا تُستخدم لـ
  أسرار إن وُجدت مفاتيح جلسات مشتقة منها — تحتاج تدقيق مواضع منفصل.
- بروتوكول الشبكة Blowfish بمفتاح 8 بايت (`KeyExchange.cpp`) — إرث البروتوكول،
  لا يُغيَّر دون كسر التوافق، لكن لا يُعتمد عليه لسرية حقيقية.

### 10. `_snprintf` في MSVC لا ينهي البفر عند الاقتطاع
- 240 استخداماً لـ `_snprintf`. كثير منها يستخدم `sizeof-1` (يخفف)،
  لكن أي موضع لم يفعل ذلك قد يترك سلسلة بلا `\0` تُقرأ لاحقاً خارج الحد.
  يحتاج فحص موضعي قبل إغلاق هذا البند.

### 11. `alloca` بحجوم خارجية
- 58 موضعاً، أبرزها `tools\OpenVSROStudio\thirdparty\imgui\imgui_draw.cpp:764,1011`
  (`points_count` من المستدعي) ومكتبات الصوت أعلاه. تجاوز ستاك عند حجم كبير.

---

## ما هو سليم (مؤكد بالقراءة)
- `CSockStream::ProcessRecvData` (`SockStream.cpp:867-976`) يفحص السعة قبل
  كل `memcpy` ويرفض `SOCK_ERR_BAD_SIZE`، ويخصص البفر الكبير فقط بعد فحص
  `wTotal <= MSG_SIZE_MASK`.
- `CMsg::ReadBytes/WriteBytes` (`Msg.cpp:103-118`) يفحصان الحدود قبل النسخ.
- `CMsgPool::DumpEntries` (`MsgPool.cpp:59-66`) يحدّ الطول بـ 500 وبالنهاية الفعلية.
- `CDBQuery::ExecuteFormat` نفسه يستخدم `_vsnprintf_s` (لا فيض بفر) —
  المشكلة في البناء النصي والتنفيذ بعد الاقتطاع، لا في الفيض.
- `CJArchiveFm::TryReadString` (انظر 7) ينمو بالبيانات الفعلية فقط.

---

## ترتيب الإصلاح المقترح
1. حدود حقيقية بدل assert (بند 1) — يغلق عائلة كاملة.
2. معاملات SQL ممررة + إزالة مسارات `%s` الخام (بند 2).
3. سقف فك الضغط وفحص `m_dwSize` (بند 3) وسقف أجزاء MassiveMsg (بند 4).
4. تحويل `strcpy/sprintf/strcat` في CPFileManager وScheduleData وPackPath
   وXTrap4Server إلى البدائل الآمنة (بند 5).
5. ترقية zlib/lua/vorbis/jpeg أو عزلها (بند 6)، وإصلاح TGA وJArchiveFm (بند 7).
6. هاش كلمات السر (bcrypt/PBKDF2) وCSPRNG للأسرار (بند 9).

> أُصلح ما أمكن إصلاحه بأمان في نفس الجلسة (انظر القسم التالي)،
> وبقيت بنود موثقة بانتظار عمل أكبر (معاملات SQL كاملة، ترقية مكتبات).

---

## الإصلاحات المنفذة في هذه الجلسة (2026-12-15)

### تم إصلاحه والتحقق منه ببناء ناجح
- حدود حقيقية بدل assert في `PtrAt` — يرمي عند تجاوز بدل تمرير مؤشر خاطئ:
  `JMX_Library\BSNet\Msg.cpp`
- منع تنفيذ استعلام مقتطع عند امتلاء البفر:
  `JMX_Library\BSLib\DB\DBQuery.cpp`
- اقتباس الاسم الخام في فحص الاسم:
  `JMX_CommonServers\GlobalManager\GlobalManagerJobs.cpp`
- سقف 64MB وفحص حجم أدنى في فك الضغط:
  `Common\Framework\FileTransMgrFM.cpp`
- سقف 1024 جزءاً وحارس قائمة فارغة:
  `Common\Framework\MassiveMsg.cpp`
- قراءة السلاسل بالطريقة المحدودة فقط (بلا تخصيص من طول فاسد):
  `JMX_Library\GFXFileManager\JArchiveFm.cpp`
- حدود الأبعاد وفحص قصير القراءة في محمل الصور (مسارا الملف والأرشيف):
  `JMX_Library\gfx\gfxmainframe\Tga.cpp`
- سقف حجم وفحص قراءة كاملة لملف الاتفاقية:
  `SilkroadOnline\Client\Launcher\Agreement.cpp`
- تحويل شامل للدوال غير المحدودة إلى الآمنة حيث الحجم معروف
  (المسارات والسلاسل والتنسيقات)، في:
  `CPFileManager.cpp`، `CWFileManager.cpp`، `PackPath.cpp`،
  `FileDialog.cpp`، `IFileManager.cpp`، `ILinkedNode.cpp`، `FMInfo.cpp`،
  `FMExePath.cpp`، `ScheduleData.cpp`، `ScheduleControler.cpp`،
  `XTrap4Server.cpp`، `ImageTrans.cpp`، `BSClientDlg.cpp`،
  `ReplacerDlg.cpp`، `DownloadMgr.cpp`، `ConfigWindow.cpp`،
  `DivisionInfoButton.cpp`، `Progress.cpp`، `MStream.cpp`،
  `DownloadWindow.cpp`، `VerData.cpp`، `RTNavMeshObj.cpp`،
  `Pk2.cpp` (نسختان للمكتبة والأداة)، `gui.cpp`،
  `Pk2BrowserModule.cpp`، `StudioApp.cpp`
- إصلاح نسخة المُبدِّل القديمة من قارئ الملفات (طول سالب/ضخم،
  تخصيص بلا فحص، نسخ اسم بلا حد):
  `SilkroadOnline\Client\Replacer\FStream.cpp`
- واجهة الجدولة صارت تستقبل حجم البفر صراحة في الدالتين العامتين.

### التحقق بالبناء (ناجح)
- المكتبات الافتراضية: 375 خطوة، نجاح.
- كل السيرفرات: 215 خطوة، نجاح.
- المشغّل والمبدِّل ومكتبات الصور والحماية والبيانات:
  111 خطوة، نجاح (ثم إعادة بناء ناجحة بعد تحويلات المسارات).
- بناء العميل الكامل (`sro_client`) لم يُطلب ولم يُعتمد — لم يُتحقق منه.

### الأعداد قبل وبعد (كود المشروع كله يشمل مكتبات الطرف الثالث)
- `strcpy`: من 94 إلى 18 (الباقي مكتبات طرف ثالث وتعليقات ونواتج بلا حجم في الواجهة).
- `sprintf`: من 88 إلى 21 (الباقي طرف ثالث).
- `strcat`: من 37 إلى 13 (الباقي طرف ثالث وواجهات).
- النسخ الآمنة (`strcpy_s` وأخواتها): من 392 إلى 470+.

### باقٍ لم يُصلح (موثق بانتظار عمل أكبر)
- معاملات SQL ممررة بدل البناء النصي في 98 موضعاً — يحتاج إعادة هيكلة
  لمسار الاستعلام كله، لا ترقيعاً موضعياً آمناً.
- ترقية `zlib-1.1.4` و`lua-5.1` و`libvorbis-1.2.0` و`jpeg-6b` — يحتاج
  جلب إصدارات ومراجعة توافق.
- دوال واجهة بلا معامل حجم (`pszOut`) في مدير الملفات — الواجهة جزء
  من توافق ثنائي (vtable) ولا يمكن تغيير توقيعها بحرية.
- هاش MD5 لكلمات السر وعشوائية `rand` — يحتاج قرار تصميم (خوارزمية
  وتوافق بيانات قائمة).
- `alloca` في مكتبات الصوت وImGui — طرف ثالث، يُعالج مع الترقية.
- مواضع `_makepath_s` ذات البفر المتداخل (نفس البفر مصدراً ووجهة)
  تعمل عملياً لكنها تستحق اختبار تشغيل على المشغّل الحقيقي.
- استثناءات القراءة القصيرة على الحزم المشوهة ما زالت تُسقط الجلسة —
  سلوك مقصود جزئياً في الإطار الأصلي، وتخفيفه يحتاج مراجعة معالجات الأخطاء.

---

## جولة الإكمال (2026-12-15، لاحقاً)

### ما اكتمل في هذه الجولة
- كل مواضع SQL الخام بأسماء العملاء صارت مقتبسة (مضاعفة علامة التنصيص):
  أسماء النقابات والأصدقاء والحيوانات والألقاب وأسماء الشخصيات في
  مسارات الإنشاء والتسمية والحظر والتخزين، في ملفات:
  `Guild.cpp`، `Messenger.cpp`، `AdminQueryJobs.cpp`،
  `AQCharDataQueries.cpp`، `AQDBLoaders.cpp`،
  `GlobalManagerJobs.cpp`، `AsyncQuery.cpp`، `AsyncQuery_Trijob.cpp`،
  `AsyncQuery_WhisperBlockingJob.cpp`، `AsyncQuery_Storage.cpp`
- بفرات الخرج في واجهة مدير الملفات صارت محدودة بسقف المسار القياسي
  رغم غياب معامل الحجم في التوقيع (عقد البنية الداخلية للمشروع).
- كل مواضع `_snprintf` في أدوات المشروع صارت `_snprintf_s` منهياً دائماً.
- بذور العشوائية في السيرفرات والمشغّل صارت ممزوجة من الوقت وعلامة
  العملية ومعرف الخيط (بدل الوقت وحده أو علامة الدقة وحدها).
- فرع الطباعة في `gzio.c` القديم صار محدوداً بصيغ مايكروسوفت الآمنة.
- تخصيصات `alloca` في رسم المضلعات صارت تذهب للمكدسة (heap) فوق 8KB.

### الباقي الحقيقي (لا يمكن إكماله بترقيع موضعي)
- معاملات SQL الممررة كاملة: تحتاج إعادة كتابة طبقة الاستعلام.
- ترقية المكتبات القديمة كاملة: تحتاج إصدارات جديدة واختبار توافق.
- هاش كلمات السر: التغيير يكسر التوافق مع إجراءات قاعدة البيانات
  القائمة، ويحتاج هجرة بيانات منسقة.
- مفكك `inflate` القديم: لم يُستبدل، لكن مدخله صار محدود الحجم
  من كل المسارات المستخدمة في المشروع.
