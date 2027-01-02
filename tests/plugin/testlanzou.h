// Fake 蓝奏云 for the lanzou plugin. Synthetic pages shaped like the real ones: an Aliyun WAF challenge in front of
// every page, a file page with an /fn? iframe, an fn page with commented-out decoy ajax calls, a password page,
// a folder page with paged ajax, a dom/file/ link that answers 302 or a "verify" page. No real page text or tokens.
#pragma once

#include "testhttpserver.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrlQuery>

class FakeLanzou {
public:
    static constexpr auto kWafKey = "1f2e3d4c5b6a79880011223344556677889900aa";   // not the live default
    static constexpr auto kAcw = "0123456789abcdef0123456789abcdef01234567";
    static constexpr auto kSign = "SIGN-fn-good";
    static constexpr auto kPwdSign = "SIGN-pwd-good";
    static constexpr auto kPassword = "k9x2";
    static constexpr auto kFolderPassword = "f0ld";

    int challenges = 0;
    int folderPages = 0;
    QList<QByteArray> ajaxBodies;
    QList<QByteArray> verifyEls;

    explicit FakeLanzou(TestHttpServer &server) : m_server(server)
    {
        waf("/i100", [this](const TestRequest &) { return html(filePage("demo 包.zip", "/fn?AbC1")); });
        waf("/i200", [this](const TestRequest &) { return html(filePage("verify.bin", "/fn?AbC2")); });
        waf("/fn", [](const TestRequest &r) {
            const QByteArray file = r.target.endsWith("AbC2") ? "200" : "100";
            return html(fnPage(file));
        });
        waf("/i300", [](const TestRequest &) { return html(passwordPage()); });
        waf("/idead", [](const TestRequest &) { return html("<html><body><div class=\"off\">文件取消分享了</div></body></html>"); });
        waf("/b400", [](const TestRequest &) { return html(folderPage()); });
        m_server.handle("/ajaxm.php", [this](const TestRequest &r) { return ajaxm(r); });
        m_server.handle("/ajaxfolder.php", [this](const TestRequest &r) { return folder(r); });
        waf("/file/", [this](const TestRequest &r) { return fileLink(r); });
        waf("/file/ajax.php", [this](const TestRequest &r) {
            const QUrlQuery q(QString::fromUtf8(r.body));
            verifyEls << q.queryItemValue("el").toUtf8();
            if (r.method != "POST" || q.queryItemValue("el") != "2" || q.queryItemValue("sign") != "VSIGN"
                || q.queryItemValue("file") != "VFILE")
                return json({{"zt", 0}});
            return json({{"zt", 1}, {"dom", QJsonValue::Null}, {"url", m_server.url("/real/verify.bin?fn=verify.bin")}});
        });
    }

    // Cookie the page computes from arg1: XOR with the key the page hides as swapped-case base64
    static QByteArray challengePage()
    {
        const QByteArray key(kWafKey), target(kAcw);
        QByteArray u;
        for (int i = 0; i < 40; i += 2)
            u += QByteArray::number(target.mid(i, 2).toInt(nullptr, 16) ^ key.mid(i, 2).toInt(nullptr, 16), 16)
                     .rightJustified(2, '0');
        u = u.toUpper();
        QList<int> m;   // a fixed permutation of 1..40
        for (int i = 0; i < 40; ++i)
            m << (i * 7) % 40 + 1;
        QByteArray arg1(40, '0');
        for (int z = 0; z < 40; ++z)
            arg1[m[z] - 1] = u[z];
        QByteArray list;
        for (int v : m)
            list += (list.isEmpty() ? "0x" : ",0x") + QByteArray::number(v, 16);
        QByteArray hidden = key.toBase64();
        for (char &c : hidden)
            c = QChar::isUpper(c) ? char(QChar::toLower(c)) : QChar::isLower(c) ? char(QChar::toUpper(c)) : c;
        return "<html><script>var arg1='" + arg1 + "';(function(){var N=['bm90aGluZw','" + hidden
               + "','c2V0Q29va2ll'];for(var m=[" + list + "],p=N[1],q=[],u='',v='',x=0;x<arg1.length;x++){}"
                 "document.cookie='acw_sc__v2='+v;document.location.reload();})();</script></html>";
    }

private:
    static TestRoute html(const QByteArray &body) { return {200, "text/html; charset=utf-8", body, {}, {}}; }
    static TestRoute json(const QJsonObject &o)
    {
        return {200, "text/json;charset=utf-8", QJsonDocument(o).toJson(QJsonDocument::Compact), {}, {}};
    }
    static bool hasCookie(const TestRequest &r, const QByteArray &pair)
    {
        for (const QByteArray &c : r.headers.value("cookie").split(';'))
            if (c.trimmed() == pair)
                return true;
        return false;
    }
    void waf(const QByteArray &path, TestHandler h)
    {
        m_server.handle(path, [this, h](const TestRequest &r) {
            if (!hasCookie(r, QByteArray("acw_sc__v2=") + kAcw)) {
                ++challenges;
                TestRoute c = html(challengePage());
                c.extraHeaders << "Set-Cookie: acw_tc=t0k3n; path=/; HttpOnly";
                return c;
            }
            return h(r);
        });
    }
    static QByteArray filePage(const QByteArray &name, const QByteArray &fn)
    {
        return "<!DOCTYPE html><html><head><title>" + name + " - 蓝奏云</title>"
               "<meta name=\"description\" content=\"文件大小：1.5 M\" /></head><body>"
               "<div class=\"d\"><div style=\"font-size: 30px;\">" + name + "</div>"
               "<span class=\"p7\">文件大小：</span>1.5 M<br>"
               "<iframe class=\"ifr2\" name=\"1\" src=\"" + fn + "\" frameborder=\"0\"></iframe></div>"
               "<script type=\"text/javascript\">var fid = 100;</script>"
               "<script type=\"text/javascript\" src=\"/assets/pc3.js\"></script></body></html>";
    }
    static QByteArray fnPage(const QByteArray &file)
    {
        return "<html><body><script type=\"text/javascript\">\n"
               "\t\tvar down_3 = '&toolsdown';\n"
               "\t\tvar wp_sign = 'decoy';\n"
               "\t\t// var wp_sign = 'commented';\n"
               "\t\tvar wp_sign = '" + QByteArray(kSign) + "';\n"
               "\t\tvar ajaxdata = 'Wq9';\n"
               "\t\tvar kdns =1;\n"
               "\t\tif (typeof(killdns)=='undefined'){ var kdns = 0; }\n"
               "\t\t$.ajax({ type : 'post',\n"
               "\t\t\t// url : '/ajaxm.php?file=666', data : { 'sign':'bad' },\n"
               "\t\t\turl : '/ajaxm.php?file=" + file + "',//\n"
               "\t\t/* data : { 'action':'downprocess','sign':'block-decoy' }, */\n"
               "\t\tdata : { 'action':'downprocess','websignkey':ajaxdata,'signs':ajaxdata,'sign':wp_sign,'websign':'','kd':kdns,'ves':1 },\n"
               "\t\t\tdataType : 'json', success:function(msg){ var dom_down = msg.dom; } });\n"
               "</script></body></html>";
    }
    static QByteArray passwordPage()
    {
        return "<!DOCTYPE html><html><head><title>文件</title></head><body>"
               "<div class=\"n_filesize\">大小：162.9 K</div><input type=\"text\" id=\"pwd\" class=\"passwdinput\">"
               "<script type=\"text/javascript\">\n"
               "function down_p(){\n"
               "\tvar kdns =1;\n"
               "\tvar isngis = '';\n"
               "\tvar isngis = '" + QByteArray(kPwdSign) + "';\n"
               "\t//data : { 'action':'downprocess','sign':isngis,'kd':kdns,'p':'decoy' },\n"
               "\tvar pwd =document.getElementById('pwd').value;\n"
               "\t$.ajax({ type : 'post', url : '/ajaxm.php?file=300',////\n"
               "//data : { 'action':'downprocess','sign':'x','kd':kdns,'p':pwd, },/////data\n"
               "\t\tdata : { 'action':'downprocess','sign':isngis,'kd':kdns,'p':pwd, },//\n"
               "\t\tdataType : 'json' });\n"
               "}\n</script></body></html>";
    }
    static QByteArray folderPage()
    {
        return "<!DOCTYPE html><html><head><title>合集:第1期</title></head><body><div id=\"pwdload\">"
               "<input type=\"text\" name=\"pwd\" class=\"input\" id=\"pwd\" value=\"\" /></div>"
               "<script type=\"text/javascript\">\n"
               "\tvar pwd;\n\tvar pgs;\n\tvar tt1 = '1798884040';\n\tvar kk1 = 'k-hash';\n\tpgs =1;\n"
               "\tfunction file(){ var pwd = document.getElementById('pwd').value;\n"
               "\t$.ajax({ type : 'post', url : '/ajaxfolder.php?file=400',\n"
               "\t\tdata : { 'lx':2, 'fid':400, 'uid':'77', 'pg':pgs, 'rep':'0', 't':tt1, 'k':kk1, 'up':1, 'ls':1, 'pwd':pwd },\n"
               "\t\tdataType : 'json' }); }\n"
               "\tfunction more(){ $.ajax({ type : 'post', url : '/ajaxfolder.php?file=400',\n"
               "\t\tdata : { 'lx':2, 'fid':400, 'pg':pgs, 'pwd':pwd }, dataType : 'json' }); }\n"
               "</script><script>$.ajax({ url : '/savep.php', data : { 'action':'save' } });</script></body></html>";
    }
    TestRoute ajaxm(const TestRequest &r)
    {
        ajaxBodies << r.body;
        const QUrlQuery q(QString::fromUtf8(r.body));
        const QByteArray file = r.target.mid(r.target.indexOf("file=") + 5);
        const QString dom = m_server.url("");
        if (r.method != "POST" || q.queryItemValue("action") != "downprocess")
            return json({{"zt", 0}, {"inf", "bad request"}});
        if (file == "100" || file == "200") {
            if (q.queryItemValue("sign") != kSign || q.queryItemValue("signs") != "Wq9"
                || q.queryItemValue("websignkey") != "Wq9" || q.queryItemValue("kd") != "0" || q.queryItemValue("ves") != "1")
                return json({{"zt", 0}, {"inf", "sign"}});
            return json({{"zt", 1}, {"dom", dom}, {"url", file == "100" ? "?tok100" : "?tok200"}, {"inf", 0}});
        }
        if (file == "300") {
            if (q.queryItemValue("sign") != kPwdSign || q.queryItemValue("kd") != "1")
                return json({{"zt", 0}, {"inf", "sign"}});
            if (q.queryItemValue("p") != kPassword)
                return json({{"zt", 0}, {"dom", dom}, {"url", 0}, {"inf", "密码错误"}});
            return json({{"zt", 1}, {"dom", dom}, {"url", "?tok300"}, {"inf", "秘密 文档.txt"}});
        }
        return json({{"zt", 0}, {"inf", "no file"}});
    }
    TestRoute folder(const TestRequest &r)
    {
        const QUrlQuery q(QString::fromUtf8(r.body));
        if (q.queryItemValue("t") != "1798884040" || q.queryItemValue("k") != "k-hash" || q.queryItemValue("fid") != "400")
            return json({{"zt", 0}, {"info", "bad"}});
        if (q.queryItemValue("pwd") != kFolderPassword)
            return json({{"zt", 3}, {"info", "密码不正确"}});
        ++folderPages;
        QJsonArray text;
        const int pg = q.queryItemValue("pg").toInt();
        if (pg == 1) {
            text << QJsonObject{{"icon", "zip"}, {"t", 1}, {"id", "https://ads.example/x"}, {"name_all", "广告"}, {"size", "1 M"}};
            for (int i = 0; i < 48; ++i)
                text << QJsonObject{{"icon", "zip"}, {"t", 0}, {"id", QStringLiteral("i5%1").arg(i, 2, 10, QLatin1Char('0'))},
                                    {"name_all", QStringLiteral("part%1.zip").arg(i)}, {"size", "2.0 M"}};
            text << QJsonObject{{"icon", "exe"}, {"t", 0}, {"id", "i100?webpage=Wp_1"}, {"name_all", "setup &amp; go.exe"},
                                {"size", "54.1 M"}};
        } else if (pg == 2) {
            text << QJsonObject{{"icon", "txt"}, {"t", 0}, {"id", "i300"}, {"name_all", "readme.txt"}, {"size", "1 K"}};
        }
        return json({{"zt", 1}, {"info", "sucess"}, {"text", text}});
    }
    TestRoute fileLink(const TestRequest &r)
    {
        if (!hasCookie(r, "down_ip=1"))
            return html("<html>no down_ip</html>");
        if (r.target.endsWith("?tok100") || r.target.endsWith("?tok300")) {
            TestRoute t{302, "text/html", "", {}, {}};
            const QByteArray name = r.target.endsWith("?tok100") ? "demo.zip" : "secret.txt";
            t.extraHeaders << "Location: /real/" + name << "Set-Cookie: down_ip=1; path=/";
            return t;
        }
        if (r.target.endsWith("?tok200")) {
            return html("<html><body><div id=\"box1\"><div id=\"go\" class=\"submit goto\"><div onclick=\"down_r(1);\">验证并下载</div></div></div>"
                        "<div id=\"box2\"><div id=\"sub\" class=\"submit\"><div onclick=\"down_r(2);\">验证并下载</div></div></div>"
                        "<div id=\"box3\"><div id=\"sub2\" class=\"submit goto\"><div onclick=\"down_r(3);\">验证并下载</div></div></div>"
                        "<script type=\"text/javascript\">\nfunction down_r(el){\n\t$.ajax({ type : 'post', url : 'ajax.php',\n"
                        "\t\tdata : { 'file':'VFILE','el':el,'sign':'VSIGN' }, dataType : 'json' });\n}\n</script></body></html>");
        }
        return {404, "text/plain", "gone", {}, {}};
    }

    TestHttpServer &m_server;
};
