import argparse
import gzip
import logging
import re
import sys
import time
import xml.etree.ElementTree as ET
from email.utils import parsedate_to_datetime
from pathlib import Path
from urllib.parse import quote, unquote, urlsplit, urlunsplit
from urllib.robotparser import RobotFileParser

import requests
import yaml
from pymongo import MongoClient, UpdateOne
from pymongo.errors import DocumentTooLarge

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from corpus.text import extract_text

REQUEST_TIMEOUT_SECONDS = 30
DEFAULT_RETRY_AFTER_SECONDS = 60

log = logging.getLogger("crawler")


class RateLimited(requests.RequestException):
    def __init__(self, url, until):
        self.until = until
        super().__init__(f"{url}: пауза до {time.ctime(until)}")


class Robots(RobotFileParser):
    """RobotFileParser с поддержкой * и $ в путях (они используются Иви)."""

    def can_fetch(self, useragent, url):
        if self.disallow_all or not self.last_checked:
            return False
        if self.allow_all:
            return True
        entries = [entry for entry in self.entries if entry.applies_to(useragent)]
        if not entries and self.default_entry:
            entries = [self.default_entry]
        parts = urlsplit(url)
        path = unquote(parts.path or "/") + ("?" + unquote(parts.query) if parts.query else "")
        matches = []
        for entry in entries:
            for rule in entry.rulelines:
                pattern = unquote(rule.path)
                anchored = pattern.endswith("$")
                if anchored:
                    pattern = pattern[:-1]
                regex = "^" + ".*".join(re.escape(part) for part in pattern.split("*"))
                if anchored:
                    regex += "$"
                if re.search(regex, path):
                    matches.append((len(pattern.replace("*", "").encode()), rule.allowance))
        return max(matches)[1] if matches else True


def normalize_url(url):
    scheme, host, path, query, _ = urlsplit(url)
    return urlunsplit((scheme.lower(), host.lower(), quote(unquote(path)), query, ""))


class Crawler:
    def __init__(self, config, db):
        logic = config["logic"]
        self.delay_seconds = logic["delay_seconds"]
        self.recrawl_seconds = logic["recrawl_seconds"]
        self.user_agent = logic["user_agent"]
        self.sources = config["sources"]

        self.http = requests.Session()
        self.http.headers["User-Agent"] = self.user_agent
        self.last_response_at = {}

        self.documents = db.documents
        self.frontier = db.frontier
        self.categories = db.categories
        self.hosts = db.crawl_hosts
        self.discovery = db.crawl_discovery
        self.robots_cache = {}
        self.documents.create_index("url", unique=True)
        self.frontier.create_index("url", unique=True)
        self.frontier.create_index([("next_crawl", 1), ("_id", 1)])
        self.frontier.create_index([("source", 1), ("next_crawl", 1), ("_id", 1)])

    def run(self, once=False, max_pages=None):
        while True:
            for source in self.sources:
                state = self.discovery.find_one({"_id": source["name"]}) or {}
                if state.get("next_check", 0) > time.time() or not self.host_ready(source["url"]):
                    continue
                try:
                    self.discover(source)
                    next_check = time.time() + self.recrawl_seconds
                except RateLimited as error:
                    next_check = error.until
                    log.warning("%s: %s", source["name"], error)
                except (requests.RequestException, ET.ParseError, OSError, EOFError, ValueError) as error:
                    next_check = time.time() + DEFAULT_RETRY_AFTER_SECONDS
                    log.warning("%s: %s", source["name"], error)
                self.discovery.update_one({"_id": source["name"]}, {"$set": {"next_check": next_check}}, upsert=True)
            self.crawl_due_pages(max_pages)
            if once:
                return
            checks = []
            for source in self.sources:
                host = self.hosts.find_one({"_id": urlsplit(source["url"]).netloc}) or {}
                discovery = self.discovery.find_one({"_id": source["name"]}) or {}
                checks.append(max(host.get("until", 0), discovery.get("next_check", 0)))
                page = self.frontier.find_one({"source": source["name"]}, sort=[("next_crawl", 1)])
                if page:
                    checks.append(max(host.get("until", 0), page["next_crawl"]))
            next_check = min(checks) if checks else time.time() + self.recrawl_seconds
            log.info("проход завершён, следующая проверка: %s", time.ctime(next_check))
            time.sleep(min(60, max(1, next_check - time.time())))

    def crawl_due_pages(self, max_pages=None):
        pass_started = time.time()
        attempted = 0
        while pages := self.next_page_of_each_source(pass_started):
            for page in pages:
                if max_pages is not None and attempted >= max_pages:
                    return
                self.crawl(page)
                attempted += 1

    def next_page_of_each_source(self, due_by):
        pages = [
            self.frontier.find_one({"source": source["name"], "next_crawl": {"$lte": due_by}}, sort=[("next_crawl", 1), ("_id", 1)])
            for source in self.sources
            if self.host_ready(source["url"])
        ]
        return [page for page in pages if page]

    def discover(self, source):
        robots = self.get_robots(source)
        if source.get("type") == "sitemap":
            self.discover_sitemap(source, source["sitemap"], robots, set())
            return
        for category in source["categories"]:
            self.discover_category(source, category, robots)

    def get_robots(self, source):
        cached = self.robots_cache.get(source["url"])
        if cached and cached[0] > time.time():
            return cached[1]
        robots = Robots()
        try:
            response = self.get(source["url"] + "/robots.txt")
            robots.parse(response.text.splitlines())
        except requests.HTTPError as error:
            if error.response.status_code in (404, 410):
                robots.parse([])
            else:
                raise
        self.robots_cache[source["url"]] = (time.time() + min(3600, self.recrawl_seconds), robots)
        return robots

    def host_ready(self, url):
        state = self.hosts.find_one({"_id": urlsplit(url).netloc}) or {}
        return state.get("until", 0) <= time.time()

    def discover_sitemap(self, source, url, robots, visited):
        if (url in visited or urlsplit(url).netloc != urlsplit(source["url"]).netloc
                or urlsplit(url).scheme not in ("http", "https")):
            return
        visited.add(url)
        state_id = f"{source['name']}:sitemap:{url}"
        state = self.categories.find_one({"_id": state_id})
        if state and state.get("done") and state["listed_at"] + self.recrawl_seconds > time.time():
            return
        if not robots.can_fetch(self.user_agent, url):
            return
        data = self.get(url).content
        if data.startswith(b"\x1f\x8b"):
            data = gzip.decompress(data)
        root = ET.fromstring(data)
        locations = [node.text.strip() for node in root.findall(".//{*}loc") if node.text]
        kind = root.tag.rsplit("}", 1)[-1]
        if kind == "sitemapindex":
            for child in locations:
                if re.search(source["sitemap_pattern"], urlsplit(child).path):
                    self.discover_sitemap(source, child, robots, visited)
        elif kind == "urlset":
            operations = []
            for location in locations:
                page_url = normalize_url(location)
                parts = urlsplit(page_url)
                if (parts.netloc == urlsplit(source["url"]).netloc
                        and parts.scheme in ("http", "https")
                        and not parts.query
                        and re.fullmatch(source["page_pattern"], parts.path)
                        and robots.can_fetch(self.user_agent, page_url)):
                    operations.append(UpdateOne({"url": page_url}, {"$setOnInsert": {
                        "source": source["name"], "next_crawl": 0,
                    }}, upsert=True))
                    if len(operations) >= 500:
                        self.frontier.bulk_write(operations, ordered=True)
                        operations = []
            if operations:
                self.frontier.bulk_write(operations, ordered=True)
        else:
            raise ValueError(f"Неизвестный формат sitemap: {url}")
        self.categories.replace_one({"_id": state_id}, {
            "_id": state_id, "done": True, "listed_at": time.time(),
        }, upsert=True)
        log.info("%s: обработано %d ссылок sitemap", source["name"], len(locations))

    def discover_category(self, source, category, robots):
        state_id = f"{source['name']}:{category}"
        state = self.categories.find_one({"_id": state_id})
        if state is None or (state["done"] and state["listed_at"] + self.recrawl_seconds <= time.time()):
            state = {"_id": state_id, "continue": {}, "done": False}
        while not state["done"]:
            response = self.get(source["url"] + "/w/api.php", params={
                "action": "query",
                "format": "json",
                "formatversion": 2,
                "generator": "categorymembers",
                "gcmtitle": category,
                "gcmnamespace": 0,
                "gcmlimit": "max",
                "prop": "info",
                "inprop": "url",
                **state["continue"],
            }).json()
            pages = response.get("query", {}).get("pages", [])
            for page in pages:
                url = normalize_url(page["fullurl"])
                if robots.can_fetch(self.user_agent, url):
                    self.frontier.update_one(
                        {"url": url},
                        {"$setOnInsert": {"source": source["name"], "next_crawl": 0}},
                        upsert=True,
                    )
            state["continue"] = response.get("continue", {})
            state["done"] = "continue" not in response
            state["listed_at"] = int(time.time())
            self.categories.replace_one({"_id": state_id}, state, upsert=True)
            log.info("%s: найдено %d страниц", state_id, len(pages))

    def crawl(self, page):
        url = page["url"]
        headers = {"If-Modified-Since": page["last_modified"]} if page.get("last_modified") else {}
        update = {"next_crawl": int(time.time()) + self.recrawl_seconds}
        try:
            source = next(s for s in self.sources if s["name"] == page["source"])
            if not self.get_robots(source).can_fetch(self.user_agent, url):
                self.frontier.update_one({"_id": page["_id"]}, {"$set": update})
                return
            response = self.get(url, headers=headers)
            if response.status_code == 304:
                log.info("не изменилась %s", unquote(url))
            else:
                if page["source"] == "ivi" and not extract_text(response.content, "ivi"):
                    raise ValueError("В карточке Иви отсутствуют описание и сюжет; старый документ сохранён")
                self.documents.replace_one({"url": url}, {
                    "url": url,
                    "html": response.text,
                    "source": page["source"],
                    "crawled_at": int(time.time()),
                }, upsert=True)
                update["last_modified"] = response.headers.get("Last-Modified")
                log.info("скачана %s", unquote(url))
        except RateLimited as error:
            update["next_crawl"] = error.until
            log.warning("%s", error)
        except (requests.RequestException, DocumentTooLarge, ValueError) as error:
            if not isinstance(error, requests.HTTPError) or error.response.status_code >= 500:
                update["next_crawl"] = time.time() + DEFAULT_RETRY_AFTER_SECONDS
            log.warning("ошибка %s: %s", unquote(url), error)
        self.frontier.update_one({"_id": page["_id"]}, {"$set": update})

    def get(self, url, **kwargs):
        host = urlsplit(url).netloc
        state = self.hosts.find_one({"_id": host}) or {}
        if state.get("until", 0) > time.time():
            raise RateLimited(url, state["until"])
        source = next((s for s in self.sources if urlsplit(s["url"]).netloc == host), {})
        delay = source.get("delay_seconds", self.delay_seconds)
        for attempt in range(3):
            time.sleep(max(0, self.last_response_at.get(host, 0) + delay - time.monotonic()))
            try:
                response = self.http.get(url, timeout=REQUEST_TIMEOUT_SECONDS, **kwargs)
            finally:
                self.last_response_at[host] = time.monotonic()
            if response.status_code != 429:
                break
            retry_after = response.headers.get("Retry-After", "")
            try:
                wait_seconds = int(retry_after) if retry_after.isdigit() else max(0, parsedate_to_datetime(retry_after).timestamp() - time.time())
            except (TypeError, ValueError, OverflowError):
                wait_seconds = DEFAULT_RETRY_AFTER_SECONDS
            if wait_seconds == 0 and attempt < 2:
                continue
            failures = state.get("failures", 0) + 1
            until = time.time() + max(wait_seconds, min(86400, DEFAULT_RETRY_AFTER_SECONDS * 2 ** min(failures - 1, 11)))
            self.hosts.update_one({"_id": host}, {"$set": {"until": until, "failures": failures}}, upsert=True)
            raise RateLimited(url, until)
        response.raise_for_status()
        if state.get("failures") and not urlsplit(url).path.endswith(("/robots.txt", ".xml", ".xml.gz")):
            self.hosts.delete_one({"_id": host})
        return response


def main():
    parser = argparse.ArgumentParser(description="Поисковый робот")
    parser.add_argument("config", help="путь до yaml-конфига")
    parser.add_argument("--source", help="обрабатывать только указанный источник")
    parser.add_argument("--once", action="store_true", help="один проход без ожидания следующего")
    parser.add_argument("--max-pages", type=int, help="лимит попыток загрузки карточек, только с --once")
    args = parser.parse_args()
    if args.max_pages is not None and (not args.once or args.max_pages < 1):
        parser.error("--max-pages требует --once и положительное число")
    with open(args.config, encoding="utf-8") as file:
        config = yaml.safe_load(file)
    if args.source:
        config["sources"] = [s for s in config["sources"] if s["name"] == args.source]
        if not config["sources"]:
            parser.error("источник не найден")

    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(message)s")
    with MongoClient(config["db"]["uri"]) as mongo:
        try:
            Crawler(config, mongo[config["db"]["name"]]).run(args.once, args.max_pages)
        except KeyboardInterrupt:
            log.info("остановлен")


if __name__ == "__main__":
    main()
