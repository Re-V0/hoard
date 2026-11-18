# Copyright (c) 2026 re-v0
# SPDX-License-Identifier: MPL-2.0
#
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

"""python3 -m pinfeed_ml <command>

  import-library [--folder DIR]  what the user has: B.LAIR_QT's library,
                                 or a folder of images
  fetch-model                    downloads CLIP's weights (once, ~340 MB)
  embed                          vectors for every image that has none
  fetch [--queries N] [--per-query N] [--ratings g,s]
                                 candidates from Danbooru for the feed
  train                          the taste model and the interest clusters
  status                         what the database holds
"""

import argparse
import sys
from pathlib import Path

import numpy as np

from . import db as pindb
from . import library, taste

UNLABELLED_NEGATIVE_WEIGHT = 0.15


def cmd_import(args, db):
    if args.folder:
        print(f"added {library.import_folder(db, Path(args.folder))} images from {args.folder}")
    else:
        added, skipped = library.import_blairqt(db)
        print(f"added {added} images from B.LAIR_QT's library ({skipped} skipped: videos or missing files)")


def cmd_fetch_model(args, db):
    from . import clip_vision
    print(f"model ready: {clip_vision.fetch_model()}")


def cmd_embed(args, db):
    from . import clip_vision
    rows = db.execute(
        "SELECT id, COALESCE(local_path, thumb_path), width, height FROM images WHERE id NOT IN"
        " (SELECT image_id FROM embeddings WHERE model = ?) ORDER BY id", (clip_vision.MODEL_NAME,)).fetchall()
    if not rows:
        print("every image already has a vector")
        return
    model = clip_vision.load_model()
    done = failed = 0
    for start in range(0, len(rows), args.batch):
        batch, ids = [], []
        for image_id, path, width, height in rows[start:start + args.batch]:
            try:
                image = clip_vision.open_image(Path(path))
            except (OSError, ValueError) as error:
                print(f"  {path}: {error}", file=sys.stderr)
                failed += 1
                continue
            if not width or not height:
                db.execute("UPDATE images SET width = ?, height = ? WHERE id = ?", (*image.size, image_id))
            batch.append(image)
            ids.append(image_id)
        if batch:
            for image_id, vector in zip(ids, clip_vision.embed(model, batch)):
                db.execute("INSERT OR REPLACE INTO embeddings (image_id, model, vector) VALUES (?, ?, ?)",
                           (image_id, clip_vision.MODEL_NAME, pindb.to_blob(vector)))
            db.commit()
        done += len(batch)
        print(f"  {done} / {len(rows)}")
    print(f"embedded {done} images, {failed} unreadable")


def cmd_fetch(args, db):
    from . import boorus
    ratings = set(args.ratings.split(","))
    blacklist = library.blairqt_blacklist(boorus.SITE)
    if blacklist:
        print("B.LAIR_QT's blacklist applies: " + ", ".join(sorted(blacklist)))
    added = boorus.fetch_candidates(db, args.queries, args.per_query, ratings, blacklist)
    print(f"added {added} candidates; run embed next")


def training_set(db, model: str):
    """Positives: everything kept (the library) and every like. Negatives:
    every "not for me", plus, weakly, the candidates nobody judged yet - most
    of what a site offers is not what this user would keep."""
    verdicts = dict(db.execute("SELECT image_id, verdict FROM feedback").fetchall())
    kinds = dict(db.execute("SELECT id, kind FROM images").fetchall())
    ids, x = pindb.vectors(db, model)
    y, w = [], []
    for image_id in ids:
        verdict = verdicts.get(image_id)
        if verdict == 1 or (verdict is None and kinds[image_id] == "library"):
            y.append(1.0); w.append(1.0)
        elif verdict == -1:
            y.append(0.0); w.append(1.0)
        else:
            y.append(0.0); w.append(UNLABELLED_NEGATIVE_WEIGHT)
    return ids, x, np.array(y), np.array(w)


def cmd_train(args, db):
    from .clip_vision import MODEL_NAME
    ids, x, y, w = training_set(db, MODEL_NAME)
    positives, negatives = int(y.sum()), int(len(y) - y.sum())
    if positives == 0:
        print("nothing kept or liked has a vector yet; import and embed first")
        return
    if negatives > 0:
        model = taste.train_logistic(x, y, w)
        db.execute("INSERT OR REPLACE INTO taste VALUES (?, ?, ?, ?, ?, ?)",
                   (MODEL_NAME, pindb.to_blob(model.weights), model.bias, positives, negatives, pindb.now()))
        scores = model.score(x)
        print(f"taste model: {positives} kept, {negatives} not; mean score kept {scores[y == 1].mean():.2f},"
              f" not kept {scores[y == 0].mean():.2f}")
    else:
        print("no negatives yet (no candidates, no \"not for me\"): taste model skipped")

    kept = x[y == 1]
    centroids, labels = taste.kmeans(kept, taste.cluster_count(len(kept)))
    db.execute("DELETE FROM clusters WHERE model = ?", (MODEL_NAME,))
    for idx, centroid in enumerate(centroids):
        db.execute("INSERT INTO clusters VALUES (?, ?, ?, ?)",
                   (MODEL_NAME, idx, pindb.to_blob(centroid), int((labels == idx).sum())))
    db.commit()
    print(f"{len(centroids)} interests, sizes {sorted(np.bincount(labels).tolist(), reverse=True)}")


def cmd_status(args, db):
    for kind, count in db.execute("SELECT kind, COUNT(*) FROM images GROUP BY kind"):
        print(f"{kind}: {count}")
    for model, count in db.execute("SELECT model, COUNT(*) FROM embeddings GROUP BY model"):
        print(f"vectors ({model}): {count}")
    for verdict, count in db.execute("SELECT verdict, COUNT(*) FROM feedback GROUP BY verdict"):
        print(("liked" if verdict == 1 else "not for me") + f": {count}")
    for row in db.execute("SELECT model, positives, negatives, trained_at FROM taste"):
        print(f"taste ({row[0]}): {row[1]} kept / {row[2]} not, {row[3]}")


def main(argv=None):
    parser = argparse.ArgumentParser(prog="python3 -m pinfeed_ml", description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("import-library"); p.add_argument("--folder"); p.set_defaults(run=cmd_import)
    sub.add_parser("fetch-model").set_defaults(run=cmd_fetch_model)
    p = sub.add_parser("embed"); p.add_argument("--batch", type=int, default=16); p.set_defaults(run=cmd_embed)
    p = sub.add_parser("fetch")
    p.add_argument("--queries", type=int, default=8)
    p.add_argument("--per-query", type=int, default=20)
    p.add_argument("--ratings", default="g,s", help="Danbooru ratings to keep (g, s, q, e)")
    p.set_defaults(run=cmd_fetch)
    sub.add_parser("train").set_defaults(run=cmd_train)
    sub.add_parser("status").set_defaults(run=cmd_status)
    args = parser.parse_args(argv)
    db = pindb.connect()
    try:
        args.run(args, db)
    finally:
        db.close()


if __name__ == "__main__":
    main()
