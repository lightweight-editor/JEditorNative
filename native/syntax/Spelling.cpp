#include "syntax/Spelling.h"

#include <QRegularExpression>

#include <algorithm>
#include <string_view>

namespace je {

namespace {

// 只列已知錯字，避免把人名、程式庫名稱和其他語言當成拼字錯誤。
// Match known typos so names, libraries and other languages need no exhaustive allow-list.
struct Correction {
    const char* typo;
    // GCC 不接受以字串字面值複製初始化 QLatin1StringView / GCC rejects copy-initialising QLatin1StringView from a literal.
    const char* suggestions;
};

constexpr Correction kCorrections[] = {
    {"abotu", "about"}, {"absolutly", "absolutely"}, {"acccept", "accept"}, {"accomodate", "accommodate"},
    {"accross", "across"}, {"acheive", "achieve"}, {"acount", "account"}, {"actaul", "actual"},
    {"activly", "actively"}, {"addres", "address"}, {"addtion", "addition"}, {"addtional", "additional"},
    {"adress", "address"}, {"adresses", "addresses"}, {"alot", "a lot|allot"}, {"alreay", "already"},
    {"alwasy", "always"}, {"ammount", "amount"}, {"analyzeer", "analyzer"}, {"annouce", "announce"},
    {"anohter", "another"}, {"answear", "answer"}, {"apparant", "apparent"}, {"applicaiton", "application"},
    {"arguement", "argument"}, {"arguements", "arguments"}, {"argumnet", "argument"}, {"arrary", "array"},
    {"asign", "assign"}, {"assigment", "assignment"}, {"atribute", "attribute"}, {"atributes", "attributes"},
    {"attatch", "attach"}, {"authentification", "authentication"}, {"availabe", "available"},
    {"availabel", "available"}, {"avaliable", "available"}, {"becasue", "because"}, {"becuase", "because"},
    {"befoer", "before"}, {"behaivor", "behavior"}, {"beleive", "believe"}, {"betwen", "between"},
    {"boudnary", "boundary"}, {"braket", "bracket"}, {"buid", "build"}, {"buisness", "business"},
    {"buitin", "builtin"}, {"buld", "build"}, {"calender", "calendar"}, {"caluculate", "calculate"},
    {"cancle", "cancel"}, {"catagory", "category"}, {"chanage", "change"}, {"charater", "character"},
    {"chcek", "check"}, {"chek", "check"}, {"clasess", "classes"}, {"clik", "click"}, {"colum", "column"},
    {"comand", "command"}, {"comands", "commands"}, {"commad", "command"}, {"commment", "comment"},
    {"commnet", "comment"}, {"commnets", "comments"}, {"comnent", "comment"}, {"compatability", "compatibility"},
    {"compleate", "complete"}, {"compleated", "completed"}, {"compleatly", "completely"}, {"complie", "compile"},
    {"compnent", "component"}, {"componet", "component"}, {"comptible", "compatible"}, {"computor", "computer"},
    {"comunicate", "communicate"}, {"configration", "configuration"}, {"configuraiton", "configuration"},
    {"conneciton", "connection"}, {"connet", "connect"}, {"consistant", "consistent"},
    {"construtor", "constructor"}, {"contian", "contain"}, {"contians", "contains"}, {"continous", "continuous"},
    {"controll", "control"}, {"convension", "convention"}, {"cooment", "comment"}, {"copyrigth", "copyright"},
    {"corrrect", "correct"}, {"creatd", "created"}, {"curent", "current"}, {"cusror", "cursor"},
    {"databse", "database"}, {"deafult", "default"}, {"defalut", "default"}, {"defaut", "default"},
    {"definately", "definitely"}, {"definitly", "definitely"}, {"defintion", "definition"}, {"defualt", "default"},
    {"delimeter", "delimiter"}, {"dependancies", "dependencies"}, {"dependancy", "dependency"},
    {"dependecy", "dependency"}, {"depricated", "deprecated"}, {"desciption", "description"},
    {"descripion", "description"}, {"descripton", "description"}, {"desctiption", "description"},
    {"destory", "destroy"}, {"detial", "detail"}, {"devlopment", "development"}, {"diferent", "different"},
    {"differentt", "different"}, {"diffrent", "different"}, {"direcotry", "directory"}, {"diretory", "directory"},
    {"dislay", "display"}, {"docuemnt", "document"}, {"documant", "document"}, {"documantation", "documentation"},
    {"documentaion", "documentation"}, {"documentaiton", "documentation"}, {"documet", "document"},
    {"donwload", "download"}, {"duplicte", "duplicate"}, {"editer", "editor"}, {"efficent", "efficient"},
    {"elemnt", "element"}, {"embarass", "embarrass"}, {"emty", "empty"}, {"enabel", "enable"},
    {"enviornment", "environment"}, {"enviroment", "environment"}, {"environemnt", "environment"},
    {"eror", "error"}, {"errror", "error"}, {"errros", "errors"}, {"esle", "else"}, {"especialy", "especially"},
    {"examble", "example"}, {"exampel", "example"}, {"excpetion", "exception"}, {"execept", "except"},
    {"exeption", "exception"}, {"exisitng", "existing"}, {"existance", "existence"}, {"exmaple", "example"},
    {"explict", "explicit"}, {"expresion", "expression"}, {"extenstion", "extension"}, {"extention", "extension"},
    {"faild", "failed"}, {"feautre", "feature"}, {"fiel", "file|field"}, {"fiile", "file"}, {"fistly", "firstly"},
    {"flase", "false"}, {"folowing", "following"}, {"formating", "formatting"}, {"foward", "forward"},
    {"freind", "friend"}, {"fucntion", "function"}, {"fuction", "function"}, {"funcion", "function"},
    {"funciton", "function"}, {"functoin", "function"}, {"functon", "function"}, {"funtion", "function"},
    {"genarate", "generate"}, {"geting", "getting"}, {"gloabl", "global"}, {"grammer", "grammar"},
    {"guarentee", "guarantee"}, {"hanlde", "handle"}, {"happend", "happened"}, {"helllo", "hello"},
    {"helo", "hello|help"}, {"hte", "the"}, {"ignorred", "ignored"}, {"immediatly", "immediately"},
    {"implemenation", "implementation"}, {"implementaion", "implementation"}, {"impliment", "implement"},
    {"implmentation", "implementation"}, {"importent", "important"}, {"incldue", "include"},
    {"includs", "includes"}, {"incomming", "incoming"}, {"inconsistant", "inconsistent"},
    {"independant", "independent"}, {"infromation", "information"}, {"initail", "initial"}, {"inital", "initial"},
    {"initalize", "initialize"}, {"initilize", "initialize"}, {"instal", "install"}, {"interger", "integer"},
    {"interpert", "interpreter"}, {"interprerter", "interpreter"}, {"intger", "integer"}, {"intial", "initial"},
    {"intialize", "initialize"}, {"invaild", "invalid"}, {"invlid", "invalid"}, {"isssue", "issue"},
    {"itme", "item"}, {"keybaord", "keyboard"}, {"keybord", "keyboard"}, {"langauge", "language"},
    {"languge", "language"}, {"lenght", "length"}, {"libary", "library"}, {"litteral", "literal"},
    {"loacation", "location"}, {"loacl", "local"}, {"loggin", "logging|login"}, {"makse", "makes"},
    {"managment", "management"}, {"mesage", "message"}, {"messsage", "message"}, {"methdo", "method"},
    {"methed", "method"}, {"mispeling", "misspelling"}, {"mispell", "misspell"}, {"mispelled", "misspelled"},
    {"mispelling", "misspelling"}, {"misspeld", "misspelled"}, {"misspeled", "misspelled"},
    {"misspeling", "misspelling"}, {"misspelld", "misspelled"}, {"misspelted", "misspelled"},
    {"mistaek", "mistake"}, {"misteak", "mistake"}, {"mistkae", "mistake"}, {"modifed", "modified"},
    {"moduel", "module"}, {"mulitple", "multiple"}, {"multipel", "multiple"}, {"neccessary", "necessary"},
    {"necesary", "necessary"}, {"needes", "needs"}, {"notfication", "notification"}, {"nubmer", "number"},
    {"numbr", "number"}, {"obect", "object"}, {"obejct", "object"}, {"objecct", "object"}, {"occured", "occurred"},
    {"occurence", "occurrence"}, {"occurences", "occurrences"}, {"occuring", "occurring"}, {"ocurred", "occurred"},
    {"ocurrs", "occurs"}, {"operartion", "operation"}, {"opertion", "operation"}, {"optimze", "optimize"},
    {"optinal", "optional"}, {"orginal", "original"}, {"ouput", "output"}, {"overide", "override"},
    {"paramater", "parameter"}, {"paramaters", "parameters"}, {"paramter", "parameter"},
    {"paramters", "parameters"}, {"paranthesis", "parenthesis"}, {"pasword", "password"}, {"perfrom", "perform"},
    {"perfromance", "performance"}, {"persistant", "persistent"}, {"plese", "please"},
    {"possiblity", "possibility"}, {"potentional", "potential"}, {"preformace", "performance"},
    {"previuos", "previous"}, {"priviledge", "privilege"}, {"probelm", "problem"}, {"proccess", "process"},
    {"procesing", "processing"}, {"profle", "profile"}, {"progam", "program"}, {"progammer", "programmer"},
    {"programmming", "programming"}, {"projecct", "project"}, {"propety", "property"}, {"proprety", "property"},
    {"protcol", "protocol"}, {"provied", "provided"}, {"pubilc", "public"}, {"qurey", "query"},
    {"reccomend", "recommend"}, {"recieve", "receive"}, {"recieved", "received"}, {"recieves", "receives"},
    {"recieving", "receiving"}, {"recomend", "recommend"}, {"recomended", "recommended"},
    {"recommand", "recommend"}, {"referance", "reference"}, {"referrence", "reference"}, {"refrence", "reference"},
    {"refrences", "references"}, {"regualr", "regular"}, {"remvoe", "remove"}, {"replacment", "replacement"},
    {"reponse", "response"}, {"reqest", "request"}, {"requred", "required"}, {"resouce", "resource"},
    {"respone", "response"}, {"resposne", "response"}, {"resutl", "result"}, {"retrun", "return"},
    {"retruns", "returns"}, {"retun", "return"}, {"retuns", "returns"}, {"reture", "return"},
    {"returnes", "returns"}, {"reuslt", "result"}, {"runing", "running"}, {"safty", "safety"}, {"sampel", "sample"},
    {"scipt", "script"}, {"seach", "search"}, {"seperate", "separate"}, {"seperated", "separated"},
    {"seperately", "separately"}, {"seperator", "separator"}, {"serivce", "service"}, {"seting", "setting"},
    {"setings", "settings"}, {"shoud", "should"}, {"shoudl", "should"}, {"similiar", "similar"},
    {"simle", "simple"}, {"singel", "single"}, {"smoething", "something"}, {"somthing", "something"},
    {"specfic", "specific"}, {"specifc", "specific"}, {"specifed", "specified"}, {"speeling", "spelling"},
    {"spelign", "spelling"}, {"speling", "spelling"}, {"spellin", "spelling"}, {"spellling", "spelling"},
    {"splling", "spelling"}, {"statment", "statement"}, {"stirng", "string"}, {"strign", "string"},
    {"strucutre", "structure"}, {"stucture", "structure"}, {"succes", "success"}, {"succesful", "successful"},
    {"succesfully", "successfully"}, {"successfull", "successful"}, {"successfuly", "successfully"},
    {"sucess", "success"}, {"sucessful", "successful"}, {"sucessfully", "successfully"}, {"suport", "support"},
    {"suported", "supported"}, {"synax", "syntax"}, {"systme", "system"}, {"sytem", "system"}, {"teh", "the"},
    {"templete", "template"}, {"teriminal", "terminal"}, {"testign", "testing"}, {"thier", "their"},
    {"throug", "through"}, {"thsi", "this"}, {"tihs", "this"}, {"treshold", "threshold"}, {"truely", "truly"},
    {"tyep", "type"}, {"tyop", "typo"}, {"udpate", "update"}, {"unathorized", "unauthorized"},
    {"unavaiable", "unavailable"}, {"unecessary", "unnecessary"}, {"unexpcted", "unexpected"},
    {"unexpectd", "unexpected"}, {"unfortunatly", "unfortunately"}, {"unkown", "unknown"}, {"untill", "until"},
    {"upadte", "update"}, {"useage", "usage"}, {"usefull", "useful"}, {"usuallly", "usually"}, {"vaild", "valid"},
    {"valeu", "value"}, {"valie", "value"}, {"varable", "variable"}, {"variabel", "variable"},
    {"varible", "variable"}, {"varibles", "variables"}, {"verison", "version"}, {"visable", "visible"},
    {"warining", "warning"}, {"warnning", "warning"}, {"welcom", "welcome"}, {"whcih", "which"},
    {"wheter", "whether"}, {"wierd", "weird"}, {"wiht", "with"}, {"wihtout", "without"}, {"wiill", "will"},
    {"wokring", "working"}, {"wolrd", "world"}, {"worlld", "world"}, {"writting", "writing"}, {"wrld", "world"},
    {"wrold", "world"}, {"wronng", "wrong"}, {"yuo", "you"},
};

static_assert(std::is_sorted(std::begin(kCorrections), std::end(kCorrections),
                             [](const Correction& a, const Correction& b) { return std::string_view(a.typo) < b.typo; }));

QStringList suggestions(QStringView word, const QSet<QString>& accepted) {
    const QString lower = word.toString().toLower();
    const auto found = std::lower_bound(std::begin(kCorrections), std::end(kCorrections), lower,
                                        [](const Correction& entry, const QString& key) { return QLatin1StringView(entry.typo) < key; });
    if (found == std::end(kCorrections) || QLatin1StringView(found->typo) != lower || accepted.contains(lower)) {
        return {};
    }
    const bool uppercase = word.isUpper();
    if (!uppercase && !word.sliced(1).isLower()) {
        return {};
    }
    QStringList choices = QString::fromLatin1(found->suggestions).split(u'|');
    for (auto& choice : choices) {
        if (uppercase) {
            choice = choice.toUpper();
        } else if (word.front().isUpper()) {
            choice.front() = choice.front().toUpper();
        }
    }
    return choices;
}

}  // namespace

void checkSpelling(QStringView prose, int start, const QSet<QString>& accepted, QList<SpellingIssue>& issues) {
    if (issues.size() >= EditorAnalysis::kMaxIssues || prose.isEmpty()) {
        return;
    }
    // 只檢查最後一組，略過行內程式碼、網址、信箱及路徑。
    // Only the last alternative captures a word. Skip inline code, links, mail addresses and paths.
    static const QRegularExpression tokens(QStringLiteral(
        R"re(`+[^`\n]*`+|\]\([^\n)]{0,1024}\)|(?:https?://|www\.)\S+|\b\w+(?:[.@/\\]\w+)+|\b([a-zA-Z]{3,32})\b)re"),
        QRegularExpression::UseUnicodePropertiesOption);
    auto matches = tokens.globalMatchView(prose);
    while (issues.size() < EditorAnalysis::kMaxIssues && matches.hasNext()) {
        const auto match = matches.next();
        const QStringView word = match.capturedView(1);
        if (!word.isEmpty()) {
            const auto choices = suggestions(word, accepted);
            if (!choices.isEmpty()) {
                issues.append({start + static_cast<int>(match.capturedStart(1)), word.toString(), choices});
            }
        }
    }
}

}  // namespace je
