#pragma once

#include "syntax/TextMate.h"

namespace {

constexpr char kJson[] = R"json({
  "scopeName":"source.jnotes", "name":"JNotes", "fileTypes":["jn","JNotes"],
  "patterns":[{"include":"#all"}],
  "repository":{
    "all":{"patterns":[
      {"include":"#all"},{"include":"#comment"},{"include":"#list"},
      {"match":"\\b(let|end)\\b","name":"keyword.control.jn"},
      {"match":"\\b\\d+\\b","name":"constant.numeric.integer.jn"}
    ]},
    "comment":{"begin":"/\\*","end":"\\*/","name":"comment.block.jn",
      "beginCaptures":{"0":{"name":"punctuation.definition.comment.begin"}},
      "endCaptures":{"0":{"name":"punctuation.definition.comment.end"}},
      "patterns":[{"match":"TODO","name":"constant.language.todo"}]},
    "list":{"begin":"\\[","end":"\\]","name":"punctuation.bracket",
      "contentName":"string.quoted","patterns":[{"include":"$self"}]}
  }
})json";

constexpr char kXml[] = R"xml(<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>name</key><string>J &amp; E</string>
<key>scopeName</key><string>source.je</string>
<key>fileTypes</key><array><string>je</string></array>
<key>patterns</key><array>
 <dict><key>match</key><string>(func)\s+(\w+)</string>
  <key>captures</key><dict>
   <key>1</key><dict><key>name</key><string>storage.type.function</string></dict>
   <key>2</key><dict><key>name</key><string>entity.name.function.je</string></dict>
  </dict>
 </dict>
 <dict><key>begin</key><string>&lt;&lt;([A-Z]+)$</string>
  <key>end</key><string>^\1$</string>
  <key>name</key><string>string.unquoted.heredoc.je</string>
 </dict>
</array>
</dict></plist>)xml";

inline QList<QByteArray> invalidTextMateSources() {
    return {
        R"({"scopeName":"source.none","patterns":[{"include":"$self"}]})",
        R"({"scopeName":"source.none","patterns":[{"match":"["}]})",
        R"(<plist><dict><key>name</key></dict></plist>)",
        QByteArray(kXml).replace("<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
                                 "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">",
                                 "<!DOCTYPE plist [<!ENTITY bad \"unsafe\">]>"),
        QByteArray(je::kMaxTextMateBytes + 1, ' '),
        QByteArray("<plist>") + QByteArray("<array>").repeated(90) + QByteArray("</array>").repeated(90) + "</plist>",
        QByteArray(R"({"scopeName":"source.none","patterns":[)") + QByteArray(R"({"match":"x"},)").repeated(2049) + "{}]}",
    };
}

constexpr char kAnchors[] = R"j({"scopeName":"source.demo","patterns":[
    {"include":"source.demo#nested"},{"match":"end","name":"support.function"}],
    "repository":{"nested":{"begin":"\\(","end":"\\)","name":"string",
       "patterns":[{"include":"#nested"},{"begin":"#","end":"$","name":"comment.line"}]}}})j";

constexpr char kCycles[] = R"j({"scopeName":"source.demo","patterns":[
    {"include":"$base"},{"match":"(?=a)","name":"invalid.illegal"},
    {"begin":"(?=a)","end":"(?=a)","name":"string.quoted"},
    {"match":"a+","name":"keyword.control"}]})j";

}  // namespace
