// Fake 终音社 (mikuclub) site for the hx.mikuclub plugin: synthetic pages shaped like the real theme
// (inline window.__CONFIG_*__ objects, .download_container buttons, .post-list-container[data-parameters],
// wp-json/utils/v2/post_list). No real user, cookie or article content.
#pragma once

#include "testhttpserver.h"

#include <QString>

class FakeMikuClub {
public:
    static constexpr auto kCookie = "wordpress_logged_in_0123abcd=tester%7C1890000000%7Ctoken; wp_test=1";
    static constexpr auto kExpiredCookie = "wordpress_logged_in_0123abcd=expired";

    QList<QByteArray> listQueries;

    explicit FakeMikuClub(TestHttpServer &server) : m_server(server)
    {
        server.handle("/1234567", [this](const TestRequest &r) {
            if (r.headers.value("cookie") == kCookie)
                return TestRoute{200, "text/html; charset=utf-8", article(), {}};
            return TestRoute{404, "text/html; charset=utf-8", page("未找到页面", 0, emptyPost(), notFoundBody()), {}};
        });
        server.handle("/1000001", [this](const TestRequest &r) {   // logged in, article deleted or in review
            const int user = r.headers.value("cookie") == kCookie ? 4242 : 0;
            return TestRoute{404, "text/html; charset=utf-8", page("未找到页面", user, emptyPost(), notFoundBody()), {}};
        });
        server.handle("/1000002", [this](const TestRequest &) {   // no download points
            const QByteArray post = R"({"post_id":1000002,"post_author_id":7,"post_modified":"2026-01-01","post_has_download_link":false,"post_array_download":[]})";
            return TestRoute{200, "text/html; charset=utf-8", page("只有图片 | 终音社", 4242, post, articleBody("只有图片", "<p>无正文内容</p>")), {}};
        });
        server.handle("/recent", [this](const TestRequest &r) {
            const QByteArray params = "{&quot;page&quot;:&quot;&quot;,&quot;pagename&quot;:&quot;recent&quot;,&quot;paged&quot;:0,"
                                      "&quot;custom_orderby&quot;:&quot;composite_desc&quot;,&quot;category__not_in&quot;:[44,45],"
                                      "&quot;page_type&quot;:&quot;recent&quot;}";
            const int user = r.headers.value("cookie") == kCookie ? 4242 : 0;
            const QByteArray body = "<section><div class=\"post-list-container\" data-parameters='" + params
                                    + "'><div class=\"post-list row my-2\"></div></div></section>";
            return TestRoute{200, "text/html; charset=utf-8", page("最新发布 | 终音社", user, emptyPost(), body), {}};
        });
        server.handle("/about", [this](const TestRequest &) {
            return TestRoute{200, "text/html; charset=utf-8", page("关于 | 终音社", 0, emptyPost(), "<p>about</p>"), {}};
        });
        server.handle("/wp-json/utils/v2/post_list", [this](const TestRequest &r) {
            if (r.headers.contains("x-wp-nonce") && r.headers.value("cookie") != kCookie)
                return TestRoute{403, "application/json", R"({"code":"rest_cookie_invalid_nonce"})", {}};
            listQueries << r.target.mid(r.target.indexOf('?') + 1);
            const QByteArray origin = m_server.url("").toUtf8();
            const QByteArray json = R"({"data":[)"
                R"({"id":0,"post_title":"广告","post_href":"https://ads.example.com/?ref=1"},)"
                R"({"id":501,"post_title":"合集 A &amp; B","post_href":")" + origin + R"(/501","post_image":"https://img.example.com/a.webp"},)"
                R"({"id":502,"post_title":"合集 C","post_href":"https://www.mikuclub.win/502"},)"
                R"({"id":501,"post_title":"合集 A &amp; B","post_href":")" + origin + R"(/501"})"
                R"(],"max_paged":9,"max_paged_is_cached":false,"is_cached":true})";
            return TestRoute{200, "application/json", json, {}};
        });
    }

    QByteArray article() const
    {
        const QByteArray origin = m_server.url("").toUtf8();
        const QByteArray post = R"({"post_id":1234567,"post_author_id":7,"post_modified":"2026-01-01","post_has_download_link":true,"post_array_download":[)"
            R"({"url":"https://pan.baidu.com/s/1TestShareAAAA?pwd=ab12","access_password":"ab12","password_1":"unzip.example","password_2":"","password_3":"","info":"","count":13,"status":"is_valid"},)"
            R"({"url":"https://pan.quark.cn/s/0123456789ab","access_password":"qk99","password_1":"unzip.example","password_2":"第二个密码","password_3":"","info":"备用 {点} \"引号\"};","count":2,"status":"is_valid"},)"
            R"({"url":")" + origin + R"(/files/pack.part1.rar","access_password":"","password_1":"","password_2":"","password_3":"","info":"","count":0,"status":"undetermined"},)"
            R"({"url":"https://cdn.example.net/dl/%E5%90%88%E9%9B%86.zip?sig=1","access_password":"","password_1":"p3","password_2":"","password_3":"","info":"","count":0,"status":"is_not_valid"},)"
            R"({"url":"","access_password":"","password_1":"","password_2":"","password_3":"","info":"","count":0,"status":"not_checked"})"
            R"(]})";
        const QByteArray content = "<p>另有阿里云盘: <a href=\"https://www.alipan.com/s/TestAli123\">https://www.alipan.com/s/TestAli123</a> 提取码: x7y8</p>"
                                   "<p>磁力 magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567&amp;dn=test</p>"
                                   "<p>重复 https://pan.quark.cn/s/0123456789ab</p>";
        return page("测试:合集/第1期 &amp; 样例 【10P】 | 终音社", 4242, post,
                    articleBody("测试:合集/第1期 &amp; 样例 【10P】", content) + downloadPart());
    }

private:
    static QByteArray emptyPost()
    {
        return R"({"post_id":0,"post_author_id":0,"post_modified":"","post_has_download_link":false,"post_array_download":[]})";
    }
    static QByteArray notFoundBody() { return "<h5>页面不存在</h5><p>内容已被删除 内容正被重新审核</p>"; }
    static QByteArray articleBody(const QByteArray &title, const QByteArray &content)
    {
        return "<div class=\"content\"><div class=\"content_pc d-none d-md-block mt-3\"><div class=\"article-header\">"
               "<h5 class=\"article-title fw-bold\">\n   " + title + "\n  </h5></div>"
               "<div class=\"content-part my-2 text-break fs-875\" style=\"min-height: 100px\">" + content + "</div>"
               "<div class=\"preview-images-part my-2\"><a href=\"https://pan.baidu.com/s/NotADownload\">x</a></div></div></div>";
    }
    static QByteArray downloadPart()
    {
        return "<div class=\"download-part\"><div class=\"download_container border rounded p-2\" data-index=\"0\" data-status=\"is_valid\">"
               "<input class=\"password form-control\" type=\"text\" value=\"ab12\" name=\"access_password\" readonly />"
               "<a class=\"download btn btn-sm btn-miku\" href=\"https://pan.baidu.com/s/1TestShareAAAA?pwd=ab12\">百度网盘</a></div></div>";
    }
    QByteArray page(const QByteArray &title, int userId, const QByteArray &post, const QByteArray &body) const
    {
        const QByteArray api = m_server.url("/wp-json/").toUtf8();
        return "<!DOCTYPE html><html><head><title>  " + title + "</title><script>\n"
               "    window.__CONFIG_APP__ = {\"home\":\"" + m_server.url("").toUtf8() + "\",\"api_root\":\"" + api
               + "\",\"nonce\":\"n0nce\",\"category_id\":0,\"map_emoji\":{\":a:\":\"x.png\"}};\n"
               "    window.__CONFIG_USER__ = {\"user_id\":" + QByteArray::number(userId)
               + ",\"is_admin\":false,\"user_black_list\":[],\"favorite_post_list\":[]};\n"
               "    window.__CONFIG_POST__ = " + post + ";\n"
               "    window.__CONFIG_UPLOAD__ = {\"user_array_upload_post_template_key\":[]};</script></head>"
               "<body><header><a href=\"/login\">登录 / 注册</a></header>" + body + "</body></html>";
    }

    TestHttpServer &m_server;
};
