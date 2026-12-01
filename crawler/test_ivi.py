import gzip
import os
import time
import unittest
import uuid
from email.utils import formatdate
from unittest.mock import Mock
from xml.sax.saxutils import escape

import requests
from pymongo import MongoClient

from crawler import Crawler, RateLimited, Robots
from corpus.text import extract_text


HTML = '<h1>Фильм</h1><div data-test="description_text"><p>Описание фильма.</p></div><div data-test="plot_text"><p>Подробный сюжет.</p></div><aside>Отзывы и реклама</aside>'
BASE = "https://ivi.example"


def response(body="", status=200, headers=None):
    result = requests.Response()
    result.status_code = status
    result._content = body.encode("utf-8") if isinstance(body, str) else body
    result.encoding = "utf-8"
    result.headers.update(headers or {})
    return result


def sitemap(paths, index=False):
    root, item = ("sitemapindex", "sitemap") if index else ("urlset", "url")
    rows = "".join(f"<{item}><loc>{escape(p if '://' in p else BASE + p)}</loc></{item}>" for p in paths)
    return f'<{root} xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">{rows}</{root}>'


class IviTest(unittest.TestCase):
    def setUp(self):
        self.mongo = MongoClient(os.environ.get("TEST_MONGO_URI", "mongodb://127.0.0.1:27017"), serverSelectionTimeoutMS=3000)
        self.db = self.mongo["test_ivi_" + uuid.uuid4().hex]
        self.source = {"name": "ivi", "type": "sitemap", "url": BASE,
                       "sitemap": BASE + "/sitemap.xml", "sitemap_pattern": r"^/sitemap-watch-\d+\.xml(?:\.gz)?$",
                       "page_pattern": r"^/watch/[^/]+/?$", "delay_seconds": 0}
        self.config = {"logic": {"delay_seconds": 0, "recrawl_seconds": 3600, "user_agent": "test"}, "sources": [self.source]}
        self.crawler = Crawler(self.config, self.db)
        self.responses = {
            BASE + "/robots.txt": response("User-agent: *\nDisallow: /watch/blocked*"),
            BASE + "/sitemap.xml": response(sitemap(["/sitemap-watch-1.xml", "/sitemap-person-1.xml"], True)),
            BASE + "/sitemap-watch-1.xml": response(sitemap(["/watch/1", "/watch/2"])),
            BASE + "/watch/1": response(HTML, headers={"Last-Modified": "Wed, 25 Nov 2026 00:00:00 GMT"}),
            BASE + "/watch/2": response(HTML),
        }
        self.crawler.http.get = Mock(side_effect=lambda url, **kwargs: self.responses[url])

    def tearDown(self):
        self.crawler.http.close()
        self.mongo.drop_database(self.db.name)
        self.mongo.close()

    def test_filters_sitemap_and_resumes_without_duplicate_documents(self):
        self.responses[BASE + "/sitemap-watch-1.xml"] = response(sitemap([
            "/watch/1", "/watch/1", "/watch/2", "/watch/1/reviews", "/watch/1/person",
            "/watch/series/season1", "/watch/blocked-film", "/watch/1?q=foo", "https://other.example/watch/3",
        ]))
        self.crawler.run(once=True, max_pages=1)
        self.assertEqual(self.db.frontier.count_documents({}), 2)
        self.assertEqual(self.db.documents.count_documents({}), 1)
        restarted = Crawler(self.config, self.db)
        restarted.http.get = self.crawler.http.get
        restarted.run(once=True)
        self.assertEqual(self.db.documents.count_documents({}), 2)
        requested = [call.args[0] for call in restarted.http.get.call_args_list]
        self.assertEqual(requested.count(BASE + "/sitemap-watch-1.xml"), 1)
        self.assertEqual(requested.count(BASE + "/watch/1"), 1)

    def test_gzip_and_resume_after_second_sitemap_fails(self):
        self.responses[BASE + "/sitemap.xml"] = response(sitemap(["/sitemap-watch-1.xml", "/sitemap-watch-2.xml.gz"], True))
        self.responses[BASE + "/sitemap-watch-2.xml.gz"] = response("unavailable", 503)
        with self.assertRaises(requests.HTTPError):
            self.crawler.discover(self.source)
        self.responses[BASE + "/sitemap-watch-2.xml.gz"] = response(gzip.compress(sitemap(["/watch/3"]).encode()))
        self.crawler.discover(self.source)
        self.assertEqual(self.db.frontier.count_documents({}), 3)
        requested = [call.args[0] for call in self.crawler.http.get.call_args_list]
        self.assertEqual(requested.count(BASE + "/sitemap-watch-1.xml"), 1)

    def test_refresh_finds_new_card(self):
        self.crawler.discover(self.source)
        self.db.categories.update_many({}, {"$set": {"listed_at": 0}})
        self.responses[BASE + "/sitemap-watch-1.xml"] = response(sitemap(["/watch/1", "/watch/2", "/watch/new"]))
        self.crawler.discover(self.source)
        self.assertEqual(self.db.frontier.count_documents({}), 3)

    def test_empty_or_error_page_does_not_overwrite_saved_html(self):
        self.crawler.run(once=True, max_pages=1)
        page = self.db.frontier.find_one({"url": BASE + "/watch/1"})
        for result in [response("<h1>Ошибка</h1>"), response("unavailable", 503)]:
            self.responses[page["url"]] = result
            self.crawler.crawl(page)
            self.assertEqual(self.db.documents.find_one({"url": page["url"]})["html"], HTML)
            self.assertGreater(self.db.frontier.find_one({"_id": page["_id"]})["next_crawl"], time.time())

    def test_conditional_request_keeps_document_on_304(self):
        self.crawler.run(once=True, max_pages=1)
        page = self.db.frontier.find_one({"url": BASE + "/watch/1"})
        self.responses[page["url"]] = response(status=304)
        before = self.db.documents.find_one({"url": page["url"]})
        self.crawler.crawl(page)
        self.assertEqual(self.db.documents.find_one({"url": page["url"]}), before)
        self.assertEqual(self.crawler.http.get.call_args.kwargs["headers"]["If-Modified-Since"], page["last_modified"])

    def test_persistent_429_pauses_host_across_restart(self):
        self.responses[BASE + "/watch/1"] = response(status=429, headers={"Retry-After": "120"})
        self.crawler.run(once=True)
        self.assertEqual(self.db.documents.count_documents({}), 0)
        requested = [call.args[0] for call in self.crawler.http.get.call_args_list]
        self.assertNotIn(BASE + "/watch/2", requested)
        restarted = Crawler(self.config, self.db)
        restarted.http.get = Mock()
        restarted.run(once=True)
        restarted.http.get.assert_not_called()
        state = self.db.crawl_hosts.find_one({"_id": "ivi.example"})
        self.assertGreater(state["until"], time.time() + 110)

    def test_zero_retry_after_is_bounded_and_backoff_grows(self):
        self.crawler.http.get = Mock(return_value=response(status=429, headers={"Retry-After": "0"}))
        with self.assertRaises(RateLimited):
            self.crawler.get(BASE + "/watch/1")
        self.assertEqual(self.crawler.http.get.call_count, 3)
        self.db.crawl_hosts.update_one({"_id": "ivi.example"}, {"$set": {"until": 0}})
        with self.assertRaises(RateLimited) as error:
            self.crawler.get(BASE + "/watch/1")
        self.assertGreater(error.exception.until, time.time() + 110)

    def test_retry_after_http_date_and_invalid_header(self):
        for header in [formatdate(time.time() + 300, usegmt=True), "invalid"]:
            self.db.crawl_hosts.delete_many({})
            self.crawler.http.get = Mock(return_value=response(status=429, headers={"Retry-After": header}))
            with self.assertRaises(RateLimited) as error:
                self.crawler.get(BASE + "/watch/1")
            self.assertGreater(error.exception.until, time.time() + (290 if header != "invalid" else 50))

    def test_other_source_continues_during_ivi_cooldown(self):
        self.config["sources"].append({"name": "wiki", "url": "https://wiki.example", "categories": []})
        self.responses["https://wiki.example/robots.txt"] = response("User-agent: *\nAllow: /")
        self.responses["https://wiki.example/wiki/film"] = response("wiki document")
        self.db.frontier.insert_one({"url": "https://wiki.example/wiki/film", "source": "wiki", "next_crawl": 0})
        self.responses[BASE + "/robots.txt"] = response(status=429)
        self.crawler.run(once=True)
        self.assertEqual(self.db.documents.count_documents({"source": "wiki"}), 1)

    def test_timeout_reschedules_and_preserves_document(self):
        self.crawler.run(once=True, max_pages=1)
        page = self.db.frontier.find_one({"url": BASE + "/watch/1"})
        self.crawler.http.get = Mock(side_effect=requests.Timeout("timeout"))
        self.crawler.crawl(page)
        self.assertEqual(self.db.documents.find_one({"url": page["url"]})["html"], HTML)
        self.assertGreater(self.db.frontier.find_one({"_id": page["_id"]})["next_crawl"], time.time())


class TextAndRobotsTest(unittest.TestCase):
    def test_extracts_only_description_and_plot(self):
        self.assertEqual(extract_text(HTML, "ivi"), "Описание фильма.\n\nПодробный сюжет.")
        self.assertEqual(extract_text('<h1>Ошибка</h1><script>plot_text</script>', "ivi"), "")
        self.assertEqual(extract_text('<div data-test="plot_text">Сюжет</div>', "ivi"), "Сюжет")

    def test_wikipedia_text_still_supported(self):
        html = '<div id="mw-content-text"><div class="mw-parser-output"><p>Текст</p><table class="navbox"><tr><td>Меню</td></tr></table></div></div>'
        self.assertEqual(extract_text(html, "wikipedia"), "Текст")

    def test_robots_wildcards_longest_match_and_end_anchor(self):
        robots = Robots()
        robots.parse(["User-agent: *", "Disallow: /watch/blocked*", "Allow: /watch/blocked-ok$", "Disallow: /*?*"])
        self.assertFalse(robots.can_fetch("test", BASE + "/watch/blocked-film"))
        self.assertTrue(robots.can_fetch("test", BASE + "/watch/blocked-ok"))
        self.assertFalse(robots.can_fetch("test", BASE + "/watch/blocked-ok/reviews"))
        self.assertFalse(robots.can_fetch("test", BASE + "/watch/1?q=2"))
        self.assertTrue(robots.can_fetch("test", BASE + "/watch/1"))


if __name__ == "__main__":
    unittest.main()
