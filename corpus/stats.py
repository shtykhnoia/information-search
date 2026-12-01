import argparse

import yaml
from pymongo import MongoClient

if __package__:
    from .text import extract_text
else:
    from text import extract_text


def kilobytes(size):
    return f"{size / 1024:.1f} КБ"


def main():
    parser = argparse.ArgumentParser(description="Статистика корпуса по выборке документов")
    parser.add_argument("config")
    parser.add_argument("--sample-size", type=int, default=20)
    args = parser.parse_args()
    if args.sample_size < 1:
        parser.error("--sample-size должен быть больше нуля")
    with open(args.config, encoding="utf-8") as file:
        config = yaml.safe_load(file)

    with MongoClient(config["db"]["uri"]) as mongo:
        db = mongo[config["db"]["name"]]
        for source in config["sources"]:
            name = source["name"]
            sample = list(db.documents.aggregate([{"$match": {"source": name}}, {"$sample": {"size": args.sample_size}}]))
            html_sizes = [len(document["html"].encode()) for document in sample]
            texts = [extract_text(document["html"], name) for document in sample]
            text_sizes = [len(text.encode()) for text in texts]
            words = [len(text.split()) for text in texts]

            print(f"{name}")
            print("документов в корпусе:", db.documents.count_documents({"source": name}))
            print("документов в выборке:", len(sample))
            if not sample:
                continue
            print("сырые данные выборки:", kilobytes(sum(html_sizes)))
            print("текст выборки:", kilobytes(sum(text_sizes)))
            print("средний размер документа:", kilobytes(sum(html_sizes) / len(sample)))
            print("средний объём текста:", kilobytes(sum(text_sizes) / len(sample)), f"({sum(words) // len(sample)} слов)")
            print(f"доля текста: {sum(text_sizes) / sum(html_sizes):.1%}")


if __name__ == "__main__":
    main()
