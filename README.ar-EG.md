![](https://github.com/an-tao/drogon/wiki/images/drogon-white17.jpg)

[![Build Status](https://github.com/drogonframework/drogon/actions/workflows/cmake.yml/badge.svg?branch=master)](https://github.com/drogonframework/drogon/actions)
[![Conan Center](https://img.shields.io/conan/v/drogon)](https://conan.io/center/recipes/drogon)
[![Join the telegram group at https://t.me/joinchat/_mMNGv0748ZkMDAx](https://img.shields.io/badge/Telegram-2CA5E0?style=flat&logo=telegram&logoColor=white)](https://t.me/joinchat/_mMNGv0748ZkMDAx)
[![Discord](https://img.shields.io/badge/Discord-Join%20our%20Discord-5865F2?logo=discord&logoColor=white)](https://discord.com/invite/3DvHY6Ewuj)
[![Docker image](https://img.shields.io/badge/Docker-image-blue.svg)](https://cloud.docker.com/u/drogonframework/repository/docker/drogonframework/drogon)

[English](./README.md) | [简体中文](./README.zh-CN.md) | [繁體中文](./README.zh-TW.md) | [한국어](./README.ko-KR.md) | العربية

### نظرة عامة

يُعد **Drogon** إطار عمل لتطبيقات HTTP يعتمد على C++17/20. يمكن استخدام Drogon لبناء أنواع مختلفة من برامج خوادم تطبيقات الويب بلغة C++&lrm; بسهولة. **Drogon** هو اسم تنين من المسلسل التلفزيوني الأمريكي *صراع العروش* (Game of Thrones) الذي أحبه كثيرًا.

يُعد Drogon إطار عمل متعدد المنصات، إذ يدعم Linux وmacOS وFreeBSD وOpenBSD وHaikuOS وWindows. وميزاته الرئيسية هي:

* استخدام مكتبة شبكات تعتمد الإدخال/الإخراج غير الحاجب (non-blocking I/O) وتقوم على epoll (وعلى kqueue في macOS/FreeBSD) لتوفير إدخال/إخراج شبكي عالي الأداء يعالج عددًا كبيرًا من الاتصالات في الوقت نفسه؛ لمزيد من التفاصيل راجع [نتائج اختبارات TFB](https://www.techempower.com/benchmarks/#section=data-r19&hw=ph&test=composite)؛
* توفير نمط برمجة غير متزامن (asynchronous) بالكامل؛
* دعم HTTP 1.0/1.1 (جانب الخادم وجانب العميل)؛
* آلية انعكاس (reflection) بسيطة مبنية على القوالب (templates) تفصل بين إطار البرنامج الرئيسي والمتحكمات (controllers) والعروض (views) فصلًا تامًا؛
* دعم ملفات تعريف الارتباط (cookies) والجلسات (sessions) المدمجة؛
* دعم التصيير من جهة الخادم (back-end rendering)، إذ يولّد المتحكم البيانات ويمرّرها إلى العرض لإنشاء صفحة HTML. تُوصف العروض بملفات قوالب CSP، وتُضمَّن شيفرة C++&lrm; في صفحات HTML عبر وسوم CSP، وتولّد أداة سطر الأوامر drogon ملفات شيفرة C++&lrm; اللازمة للترجمة (compilation) تلقائيًا؛
* دعم التحميل الديناميكي لصفحات العرض (الترجمة والتحميل الديناميكيان في وقت التشغيل)؛
* توفير آلية توجيه (routing) سهلة ومرنة من المسار إلى معالج المتحكم؛
* دعم سلاسل المرشحات (filter chains) لتسهيل تنفيذ منطق موحد (مثل التحقق من تسجيل الدخول، والتحقق من قيود طريقة HTTP، وغيرها) قبل معالجة طلبات HTTP؛
* دعم HTTPS (استنادًا إلى OpenSSL)؛
* دعم WebSocket (جانب الخادم وجانب العميل)؛
* دعم صيغة JSON في الطلبات والاستجابات، مما يجعله مناسبًا جدًا لتطوير تطبيقات Restful API؛
* دعم تنزيل الملفات ورفعها؛
* دعم ضغط البيانات المنقولة بـ gzip وbrotli؛
* دعم تمرير الطلبات المتتابعة (pipelining)؛
* توفير أداة سطر أوامر خفيفة، drogon_ctl، لتبسيط إنشاء مختلف الأصناف (classes) في Drogon وتوليد شيفرة العروض؛
* دعم القراءة من قواعد البيانات (PostgreSQL وMySQL/MariaDB) والكتابة إليها بشكل غير متزامن اعتمادًا على الإدخال/الإخراج غير الحاجب؛
* دعم القراءة من قاعدة بيانات sqlite3 والكتابة إليها بشكل غير متزامن اعتمادًا على مجمّع خيوط (thread pool)؛
* دعم Redis مع القراءة والكتابة غير المتزامنتين؛
* دعم معمارية ARM؛
* توفير تنفيذ ORM خفيف وسهل الاستخدام يدعم الربط المعتاد ثنائي الاتجاه بين الكائنات وقاعدة البيانات؛
* دعم الإضافات (plugins) التي يمكن تثبيتها عبر ملف الإعدادات عند التحميل؛
* دعم البرمجة الموجّهة بالجوانب (AOP) مع نقاط ربط (joinpoints) مدمجة؛
* دعم الروتينات المشتركة في C++&lrm; (C++&lrm; coroutines).

## مثال بسيط جدًا

على عكس معظم أطر عمل C++&lrm;، يمكن الحفاظ على البرنامج الرئيسي لتطبيق drogon نظيفًا وبسيطًا. يستخدم Drogon بعض الحيل لفصل المتحكمات عن البرنامج الرئيسي. ويمكن ضبط توجيه المتحكمات عبر وحدات الماكرو (macros) أو ملف الإعدادات.

فيما يلي البرنامج الرئيسي لتطبيق drogon نموذجي:

```c++
#include <drogon/drogon.h>

using namespace drogon;

int main()
{
    app().setLogPath("./")
         .setLogLevel(trantor::Logger::kWarn)
         .addListener("0.0.0.0", 80)
         .setThreadNum(16)
         .enableRunAsDaemon()
         .run();
}
```

ويمكن تبسيطه أكثر باستخدام ملف الإعدادات كما يلي:

```c++
#include <drogon/drogon.h>

using namespace drogon;

int main()
{
    app().loadConfigFile("./config.json").run();
}
```

يوفر Drogon بعض الواجهات لإضافة منطق المتحكم مباشرة في دالة `main()`&lrm;، فمثلًا يمكن للمستخدم تسجيل معالج (handler) في Drogon على هذا النحو:

```c++
app().registerHandler("/test?username={name}",
                    [](const HttpRequestPtr& req,
                       std::function<void (const HttpResponsePtr &)> &&callback,
                       const std::string &name) -> void
                    {
                        Json::Value json;
                        json["result"] = "ok";
                        json["message"] = "hello, " + name;
                        HttpResponsePtr resp = HttpResponse::newHttpJsonResponse(json);
                        callback(resp);
                    },
                    {Get,"LoginFilter"});
```

ومع أن هذه الواجهات تبدو بديهية، فإنها لا تناسب سيناريوهات منطق الأعمال المعقد. فإذا كان هناك عشرات المعالجات أو حتى مئات منها يجب تسجيلها في الإطار، أليس من الأفضل تنفيذ كل منها على حدة في صنفه الخاص؟ لذلك لا نوصي باستخدام الواجهات أعلاه ما لم يكن منطقك بسيطًا جدًا. بدلًا من ذلك، يمكننا إنشاء `HttpSimpleController` كما يلي:

```c++
/// The TestCtrl.h file
#pragma once
#include <drogon/HttpSimpleController.h>

using namespace drogon;

class TestCtrl : public HttpSimpleController<TestCtrl>
{
public:
    void asyncHandleHttpRequest(const HttpRequestPtr& req, std::function<void (const HttpResponsePtr &)> &&callback) override;
    PATH_LIST_BEGIN
    PATH_ADD("/test",Get);
    PATH_LIST_END
};

/// The TestCtrl.cc file
#include "TestCtrl.h"

void TestCtrl::asyncHandleHttpRequest(const HttpRequestPtr& req,
                                      std::function<void (const HttpResponsePtr &)> &&callback)
{
    // write your application logic here
    HttpResponsePtr resp = HttpResponse::newHttpResponse();
    resp->setBody("<p>Hello, world!</p>");
    resp->setExpiredTime(0);
    callback(resp);
}
```

**يمكن توليد معظم الشيفرة أعلاه تلقائيًا بأداة سطر الأوامر `drogon_ctl` التي يوفرها drogon** (الأمر هو `drogon_ctl create controller TestCtrl`). وكل ما على المستخدم هو إضافة منطق أعماله. في هذا المثال يعيد المتحكم السلسلة النصية `Hello, world!`&lrm; عندما يطلب العميل العنوان `http://ip/test`.

وللاستجابة بصيغة JSON ننشئ المتحكم كما يلي:

```c++
/// The header file
#pragma once

#include <drogon/HttpSimpleController.h>

using namespace drogon;

class JsonCtrl : public HttpSimpleController<JsonCtrl>
{
  public:
    void asyncHandleHttpRequest(const HttpRequestPtr &req, std::function<void(const HttpResponsePtr &)> &&callback) override;
    PATH_LIST_BEGIN
    // list path definitions here;
    PATH_ADD("/json", Get);
    PATH_LIST_END
};

/// The source file
#include "JsonCtrl.h"

void JsonCtrl::asyncHandleHttpRequest(const HttpRequestPtr &req,
                                      std::function<void(const HttpResponsePtr &)> &&callback)
{
    Json::Value ret;
    ret["message"] = "Hello, World!";
    HttpResponsePtr resp = HttpResponse::newHttpJsonResponse(ret);
    callback(resp);
}
```

لنتقدم خطوة أخرى وننشئ واجهة RESTful API توضيحية باستخدام الصنف `HttpController`، كما يلي (مع حذف ملف المصدر):

```c++
/// The header file
#pragma once
#include <drogon/HttpController.h>

using namespace drogon;

namespace api::v1
{
class User : public HttpController<User>
{
  public:
    METHOD_LIST_BEGIN
    // use METHOD_ADD to add your custom processing function here;
    METHOD_ADD(User::getInfo, "/{id}", Get); // path is /api/v1/User/{arg1}
    METHOD_ADD(User::getDetailInfo, "/{id}/detailinfo", Get); // path is /api/v1/User/{arg1}/detailinfo
    METHOD_ADD(User::newUser, "/{name}", Post); // path is /api/v1/User/{arg1}
    METHOD_LIST_END
    // your declaration of processing function maybe like this:
    void getInfo(const HttpRequestPtr &req, std::function<void(const HttpResponsePtr &)> &&callback, int userId) const;
    void getDetailInfo(const HttpRequestPtr &req, std::function<void(const HttpResponsePtr &)> &&callback, int userId) const;
    void newUser(const HttpRequestPtr &req, std::function<void(const HttpResponsePtr &)> &&callback, std::string &&userName);
  public:
    User()
    {
        LOG_DEBUG << "User constructor!";
    }
};
} // namespace api::v1
```

كما ترى، يمكن للمستخدمين استخدام `HttpController` لربط المسارات والمعاملات في الوقت نفسه، وهي طريقة ملائمة جدًا لإنشاء تطبيق RESTful API.

ويمكنك أن تلاحظ أيضًا أن جميع واجهات المعالجات غير متزامنة، إذ تُعاد الاستجابة عبر كائن رد نداء (callback). وهذا التصميم مقصود لأسباب تتعلق بالأداء، لأن النمط غير المتزامن يتيح لتطبيق drogon معالجة عدد كبير من الطلبات في الوقت نفسه بعدد قليل من الخيوط (threads).

بعد ترجمة جميع ملفات المصدر أعلاه نحصل على تطبيق ويب بسيط جدًا، وهذه بداية جيدة. **لمزيد من المعلومات، يُرجى زيارة [التوثيق](https://drogonframework.github.io/drogon-docs/#/) على GitHub**.

## الترجمة المتقاطعة (Cross-compilation)

يدعم Drogon الترجمة المتقاطعة، وعليك تعريف `CMAKE_SYSTEM_NAME` في ملف سلسلة الأدوات (toolchain file)، مثلًا:

```cmake
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR arm)
```

يمكنك تعطيل بناء الأمثلة وdrogon_ctl بتعيين `BUILD_EXAMPLES` و`BUILD_CTL` إلى `OFF` في ملف سلسلة الأدوات.

## خيارات البناء

يوفر Drogon بعض خيارات البناء، ويمكنك تفعيلها أو تعطيلها بتعيين المتغيرات المقابلة إلى `ON` أو `OFF` في سطر أوامر cmake أو ملف cmake وغيرهما.

| اسم الخيار | الوصف | القيمة الافتراضية |
| :--- | :--- | :--- |
| BUILD_CTL | بناء drogon_ctl | ON |
| BUILD_EXAMPLES | بناء الأمثلة | ON |
| BUILD_ORM | بناء orm | ON |
| COZ_PROFILING | استخدام coz لتحليل الأداء (profiling) | OFF |
| BUILD_SHARED_LIBS | بناء drogon كمكتبة مشتركة | OFF |
| BUILD_DOC | بناء توثيق Doxygen | OFF |
| BUILD_BROTLI | بناء Brotli | ON |
| BUILD_ZSTD | بناء Zstandard | ON |
| BUILD_YAML_CONFIG | بناء دعم إعدادات yaml | ON |
| USE_SUBMODULE | استخدام trantor كوحدة فرعية | ON |


## المساهمات

هذا المشروع موجود بفضل كل من يساهم فيه بالشيفرة.

<a href="https://github.com/drogonframework/drogon/graphs/contributors"><img src="https://contributors-svg.opencollective.com/drogon/contributors.svg?width=890&button=false" alt="Code contributors" /></a>

كل مساهمة مرحَّب بها. يرجى الرجوع إلى [إرشادات المساهمة](CONTRIBUTING.md) لمزيد من المعلومات.
