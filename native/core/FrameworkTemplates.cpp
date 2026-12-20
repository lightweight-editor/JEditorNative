// 網頁框架的新專案範本（像 PyCharm Professional 的 Django、Flask 與 FastAPI 專案）。
// 不執行 django-admin：專案建立時框架多半還沒安裝，所以直接寫出等同 startproject 的最小骨架，
// 再寫一份 .run/ 共用執行設定，開專案時由既有的 PyCharm 匯入建立對應的執行設定。
// The new-project templates of the web frameworks (like PyCharm Professional's Django, Flask and FastAPI
// projects). django-admin is not run: the framework is usually not installed yet when the project is created,
// so the minimal skeleton startproject would write is written directly, together with a shared .run/
// configuration that the existing PyCharm import turns into the matching run configuration on open.

#include "core/ProjectLifecycle.h"

#include <QRandomGenerator>

namespace je {

namespace {

constexpr int kSecretKeyLength = 50;
constexpr char kSecretKeyAlphabet[] = "abcdefghijklmnopqrstuvwxyz0123456789!@#$^&*(-_=+)";
constexpr char kSecretKeyToken[] = "{SECRET_KEY}";

constexpr char kManagePy[] = R"py(#!/usr/bin/env python
"""Django's command-line utility for administrative tasks."""
import os
import sys


def main():
    """Run administrative tasks."""
    os.environ.setdefault("DJANGO_SETTINGS_MODULE", "config.settings")
    try:
        from django.core.management import execute_from_command_line
    except ImportError as exc:
        raise ImportError(
            "Couldn't import Django. Are you sure it's installed and "
            "available on your PYTHONPATH environment variable? Did you "
            "forget to activate a virtual environment?"
        ) from exc
    execute_from_command_line(sys.argv)


if __name__ == "__main__":
    main()
)py";

constexpr char kDjangoSettings[] = R"py("""Django settings for this project.

https://docs.djangoproject.com/en/stable/topics/settings/
"""

import os
from pathlib import Path

BASE_DIR = Path(__file__).resolve().parent.parent

# Keep the key secret in production: set DJANGO_SECRET_KEY there.
SECRET_KEY = os.environ.get("DJANGO_SECRET_KEY", "django-insecure-{SECRET_KEY}")
DEBUG = os.environ.get("DJANGO_DEBUG", "1") == "1"
ALLOWED_HOSTS = []

INSTALLED_APPS = [
    "django.contrib.admin",
    "django.contrib.auth",
    "django.contrib.contenttypes",
    "django.contrib.sessions",
    "django.contrib.messages",
    "django.contrib.staticfiles",
]

MIDDLEWARE = [
    "django.middleware.security.SecurityMiddleware",
    "django.contrib.sessions.middleware.SessionMiddleware",
    "django.middleware.common.CommonMiddleware",
    "django.middleware.csrf.CsrfViewMiddleware",
    "django.contrib.auth.middleware.AuthenticationMiddleware",
    "django.contrib.messages.middleware.MessageMiddleware",
    "django.middleware.clickjacking.XFrameOptionsMiddleware",
]

ROOT_URLCONF = "config.urls"

TEMPLATES = [
    {
        "BACKEND": "django.template.backends.django.DjangoTemplates",
        "DIRS": [BASE_DIR / "templates"],
        "APP_DIRS": True,
        "OPTIONS": {
            "context_processors": [
                "django.template.context_processors.request",
                "django.contrib.auth.context_processors.auth",
                "django.contrib.messages.context_processors.messages",
            ],
        },
    },
]

WSGI_APPLICATION = "config.wsgi.application"

DATABASES = {
    "default": {
        "ENGINE": "django.db.backends.sqlite3",
        "NAME": BASE_DIR / "db.sqlite3",
    }
}

LANGUAGE_CODE = "en-us"
TIME_ZONE = "UTC"
USE_I18N = True
USE_TZ = True

STATIC_URL = "static/"
DEFAULT_AUTO_FIELD = "django.db.models.BigAutoField"
)py";

constexpr char kDjangoUrls[] = R"py("""URL configuration for this project."""

from django.contrib import admin
from django.http import HttpResponse
from django.urls import path


def index(request):
    return HttpResponse("Hello, Django!")


urlpatterns = [
    path("", index, name="index"),
    path("admin/", admin.site.urls),
]
)py";

constexpr char kDjangoWsgi[] = R"py("""WSGI entry point for this project."""

import os

from django.core.wsgi import get_wsgi_application

os.environ.setdefault("DJANGO_SETTINGS_MODULE", "config.settings")

application = get_wsgi_application()
)py";

constexpr char kDjangoAsgi[] = R"py("""ASGI entry point for this project."""

import os

from django.core.asgi import get_asgi_application

os.environ.setdefault("DJANGO_SETTINGS_MODULE", "config.settings")

application = get_asgi_application()
)py";

constexpr char kDjangoRun[] = R"xml(<component name="ProjectRunConfigurationManager">
  <configuration default="false" name="Django Server" type="Python.DjangoServer" factoryName="Django server">
    <envs>
      <env name="DJANGO_SETTINGS_MODULE" value="config.settings" />
    </envs>
    <option name="host" value="127.0.0.1" />
    <option name="port" value="8000" />
    <option name="additionalOptions" value="" />
    <option name="runNoReload" value="false" />
    <method v="2" />
  </configuration>
</component>
)xml";

constexpr char kFlaskApp[] = R"py(from flask import Flask

app = Flask(__name__)


@app.route("/")
def hello_world():
    return "Hello World!"


if __name__ == "__main__":
    app.run()
)py";

constexpr char kFlaskRun[] = R"xml(<component name="ProjectRunConfigurationManager">
  <configuration default="false" name="Flask (app.py)" type="Python.FlaskServer">
    <option name="target" value="app" />
    <option name="targetType" value="PYTHON" />
    <option name="additionalOptions" value="" />
    <option name="flaskDebug" value="true" />
    <method v="2" />
  </configuration>
</component>
)xml";

constexpr char kFastApiMain[] = R"py(from fastapi import FastAPI

app = FastAPI()


@app.get("/")
async def root():
    return {"message": "Hello World"}


@app.get("/hello/{name}")
async def say_hello(name: str):
    return {"message": f"Hello {name}"}
)py";

constexpr char kFastApiRequests[] = R"http(# Test your FastAPI endpoints

GET http://127.0.0.1:8000/
Accept: application/json

###

GET http://127.0.0.1:8000/hello/User
Accept: application/json

###
)http";

// 以 uvicorn 模組執行的 Python 設定：PyCharm Community 也能直接跑。
// A Python configuration that runs the uvicorn module, which PyCharm Community runs as well.
constexpr char kFastApiRun[] = R"xml(<component name="ProjectRunConfigurationManager">
  <configuration default="false" name="FastAPI (main:app)" type="PythonConfigurationType" factoryName="Python">
    <option name="SCRIPT_NAME" value="uvicorn" />
    <option name="MODULE_MODE" value="true" />
    <option name="PARAMETERS" value="main:app --reload --host 127.0.0.1 --port 8000" />
    <method v="2" />
  </configuration>
</component>
)xml";

// 每個專案自己的金鑰，不會有兩個專案共用同一把 / Each project gets its own key; no two projects share one.
QString secretKey() {
    const QLatin1StringView alphabet(kSecretKeyAlphabet);
    QString key;
    key.reserve(kSecretKeyLength);
    for (int i = 0; i < kSecretKeyLength; ++i) {
        key.append(QChar(alphabet.at(QRandomGenerator::system()->bounded(static_cast<int>(alphabet.size())))));
    }
    return key;
}

QList<ProjectFile> djangoFiles() {
    QString settings = QString::fromUtf8(kDjangoSettings);
    settings.replace(QLatin1StringView(kSecretKeyToken), secretKey());
    return {{QStringLiteral("manage.py"), QString::fromUtf8(kManagePy)},
            {QStringLiteral("config/__init__.py"), QString()},
            {QStringLiteral("config/settings.py"), settings},
            {QStringLiteral("config/urls.py"), QString::fromUtf8(kDjangoUrls)},
            {QStringLiteral("config/wsgi.py"), QString::fromUtf8(kDjangoWsgi)},
            {QStringLiteral("config/asgi.py"), QString::fromUtf8(kDjangoAsgi)},
            {QStringLiteral("requirements.txt"), QStringLiteral("django\n")},
            {QStringLiteral(".run/Django Server.run.xml"), QString::fromUtf8(kDjangoRun)}};
}

}  // namespace

QList<ProjectFile> frameworkTemplateFiles(ProjectTemplate kind) {
    switch (kind) {
    case ProjectTemplate::Django:
        return djangoFiles();
    case ProjectTemplate::Flask:
        return {{QStringLiteral("app.py"), QString::fromUtf8(kFlaskApp)},
                {QStringLiteral("requirements.txt"), QStringLiteral("flask\n")},
                {QStringLiteral(".run/Flask app.run.xml"), QString::fromUtf8(kFlaskRun)}};
    case ProjectTemplate::FastApi:
        return {{QStringLiteral("main.py"), QString::fromUtf8(kFastApiMain)},
                {QStringLiteral("test_main.http"), QString::fromUtf8(kFastApiRequests)},
                {QStringLiteral("requirements.txt"), QStringLiteral("fastapi\nuvicorn\n")},
                {QStringLiteral(".run/FastAPI main.run.xml"), QString::fromUtf8(kFastApiRun)}};
    case ProjectTemplate::PurePython:
    case ProjectTemplate::RaspberryPiGpio:
        break;
    }
    return {};
}

}  // namespace je
