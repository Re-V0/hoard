# Copyright (c) 2026 re-v0
# SPDX-License-Identifier: MPL-2.0
#
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

"""Tests of the ML half. No network, no model download: the vision
transformer is tested with random weights, the booru client with canned
answers. Run from ml/:  python3 -I -m unittest discover -s tests"""

import argparse
import io
import json
import os
import pickle
import sqlite3
import sys
import tempfile
import unittest
import warnings
import zipfile
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import numpy as np
import torch
from PIL import Image

from hoard_ml import __main__ as cli
from hoard_ml import boorus, clip_vision, library, saving, taste
from hoard_ml import db as pindb


class TempEnv(unittest.TestCase):
    """Every test gets its own database and cache."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)
        self.env = mock.patch.dict(os.environ, {"HOARD_DB": str(self.dir / "hoard.sqlite3"),
                                                "HOARD_CACHE": str(self.dir / "cache")})
        self.env.start()
        self.db = pindb.connect()

    def tearDown(self):
        self.db.close()
        self.env.stop()
        self.tmp.cleanup()

    def image_file(self, name, size=(64, 48), colour=(200, 30, 30)):
        path = self.dir / name
        Image.new("RGB", size, colour).save(path)
        return path


class Database(TempEnv):
    def test_vectors_round_trip(self):
        v = np.array([0.5, -1.25, 3.0], dtype=np.float32)
        self.assertTrue(np.array_equal(pindb.from_blob(pindb.to_blob(v)), v))
        self.assertEqual(len(pindb.to_blob(v)), 12)

    def test_normalized(self):
        rows = pindb.normalized(np.array([[3.0, 4.0], [0.0, 0.0]]))
        self.assertTrue(np.allclose(rows, [[0.6, 0.8], [0.0, 0.0]]))

    def test_schema_applies_again(self):
        pindb.connect().close()
        self.assertEqual(self.db.execute("PRAGMA user_version").fetchone()[0], 1)

    def test_an_image_is_added_once(self):
        first = pindb.add_image(self.db, kind="library", source="S", post_id="1", local_path="/a.png")
        self.assertIsNotNone(first)
        self.assertIsNone(pindb.add_image(self.db, kind="library", source="S", post_id="1", local_path="/b.png"))
        self.assertIsNone(pindb.add_image(self.db, kind="library", source="T", local_path="/a.png"))
        self.assertIsNotNone(pindb.add_image(self.db, kind="library", source="folder", local_path="/c.png"))
        self.assertIsNotNone(pindb.add_image(self.db, kind="library", source="folder", local_path="/d.png"))

    def test_deleting_an_image_takes_its_vector(self):
        image_id = pindb.add_image(self.db, kind="library", source="S", local_path="/a.png")
        self.db.execute("INSERT INTO embeddings VALUES (?, 'm', ?)", (image_id, pindb.to_blob(np.ones(4))))
        self.db.execute("DELETE FROM images WHERE id = ?", (image_id,))
        self.assertEqual(self.db.execute("SELECT COUNT(*) FROM embeddings").fetchone()[0], 0)


def two_tastes(n=200, dim=32, seed=1):
    """Two groups of unit vectors around two different directions."""
    rng = np.random.default_rng(seed)
    a, b = rng.normal(size=dim), rng.normal(size=dim)
    x = np.vstack([a + 0.6 * rng.normal(size=(n, dim)), b + 0.6 * rng.normal(size=(n, dim))])
    return pindb.normalized(x), np.r_[np.ones(n), np.zeros(n)]


class TasteModel(unittest.TestCase):
    def test_learns_to_tell_the_groups_apart(self):
        x, y = two_tastes()
        model = taste.train_logistic(x, y)
        accuracy = ((model.score(x) > 0.5) == (y == 1)).mean()
        self.assertGreater(accuracy, 0.95)

    def test_the_stored_model_works_on_raw_vectors(self):
        x, y = two_tastes(seed=2)
        model = taste.train_logistic(x, y)
        new, new_y = two_tastes(n=50, seed=2)
        self.assertGreater(((model.score(new) > 0.5) == (new_y == 1)).mean(), 0.9)
        self.assertEqual(model.weights.dtype, np.float32)

    def test_a_few_positives_against_many_negatives(self):
        x, y = two_tastes(n=300, seed=3)
        keep = np.r_[np.arange(10), np.arange(300, 600)]  # 10 kept, 300 not
        model = taste.train_logistic(x[keep], y[keep])
        self.assertGreater(model.score(x[10:300]).mean(), 0.5)  # unseen kept ones
        self.assertLess(model.score(x[300:]).mean(), 0.5)

    def test_weak_negatives_count_less(self):
        x, y = two_tastes(seed=4)
        flipped = y.copy()
        flipped[:40] = 0  # some kept ones mislabelled as weak negatives
        weights = np.ones_like(y)
        weights[:40] = 0.05
        model = taste.train_logistic(x, flipped, weights)
        self.assertGreater(model.score(x[:40]).mean(), 0.5)

    def test_kmeans_finds_the_interests(self):
        rng = np.random.default_rng(5)
        centres = pindb.normalized(rng.normal(size=(3, 16)))
        x = pindb.normalized(np.vstack([c + 0.15 * rng.normal(size=(40, 16)) for c in centres]))
        centroids, labels = taste.kmeans(x, 3)
        self.assertEqual(sorted(np.bincount(labels).tolist()), [40, 40, 40])
        self.assertTrue(np.allclose(np.linalg.norm(centroids, axis=1), 1.0, atol=1e-5))
        matched = np.max(centroids @ centres.T, axis=0)
        self.assertTrue((matched > 0.95).all(), matched)

    def test_kmeans_with_fewer_points_than_clusters(self):
        x = pindb.normalized(np.eye(3, dtype=np.float32))
        centroids, labels = taste.kmeans(x, 8)
        self.assertLessEqual(len(centroids), 3)
        self.assertEqual(len(labels), 3)

    def test_cluster_count(self):
        self.assertEqual(taste.cluster_count(3), 1)
        self.assertEqual(taste.cluster_count(10), 2)
        self.assertEqual(taste.cluster_count(97), 4)
        self.assertEqual(taste.cluster_count(10_000), 8)


class Vision(TempEnv):
    def test_preprocess_matches_clip(self):
        image = Image.new("RGB", (300, 150), (255, 128, 0))
        pixels = clip_vision.preprocess(image)
        self.assertEqual(pixels.shape, (3, 224, 224))
        expected = (np.array([255, 128, 0]) / 255.0 - clip_vision.MEAN) / clip_vision.STD
        self.assertTrue(np.allclose(pixels[:, 112, 112], expected, atol=1e-5))

    def test_preprocess_keeps_the_middle(self):
        # Left and right thirds red, middle blue: only blue survives the crop.
        image = Image.new("RGB", (672, 224), (255, 0, 0))
        image.paste((0, 0, 255), (224, 0, 448, 224))
        pixels = clip_vision.preprocess(image)
        blue = (np.array([0, 0, 1.0]) - clip_vision.MEAN) / clip_vision.STD
        self.assertTrue(np.allclose(pixels[:, 5, 5], blue, atol=1e-5))
        self.assertTrue(np.allclose(pixels[:, 218, 218], blue, atol=1e-5))

    def test_weights_load_into_the_same_shape(self):
        torch.manual_seed(0)
        small = clip_vision.VisionTransformer(32, 16, 64, 2, 1, 24).eval()
        state = {"visual." + k: v.half() for k, v in small.state_dict().items()}
        state["token_embedding.weight"] = torch.zeros(3, 3)  # the text half, ignored
        rebuilt = clip_vision.vision_from_state_dict(state)
        x = torch.randn(2, 3, 32, 32)
        with torch.inference_mode():
            self.assertTrue(torch.allclose(small.half().float()(x), rebuilt(x), atol=1e-4))

    def test_embed_gives_unit_rows(self):
        torch.manual_seed(0)
        model = clip_vision.VisionTransformer(224, 32, 64, 1, 1, 16).eval()
        images = [Image.new("RGB", (100, 80), c) for c in [(255, 0, 0), (0, 255, 0), (0, 0, 255)]]
        out = clip_vision.embed(model, images, batch_size=2)
        self.assertEqual(out.shape, (3, 16))
        self.assertTrue(np.allclose(np.linalg.norm(out, axis=1), 1.0, atol=1e-5))

    def test_first_frame_of_an_animation(self):
        path = self.dir / "a.gif"
        frames = [Image.new("RGB", (8, 8), c) for c in [(255, 0, 0), (0, 0, 255)]]
        frames[0].save(path, save_all=True, append_images=frames[1:])
        self.assertEqual(clip_vision.open_image(path).convert("RGB").getpixel((4, 4)), (255, 0, 0))

    def test_a_bad_download_is_not_kept(self):
        class Body:
            headers = {"Content-Length": "4"}
            def __init__(self): self.left = [b"evil", b""]
            def read(self, _): return self.left.pop(0)
            def __enter__(self): return self
            def __exit__(self, *a): return False
        with mock.patch("urllib.request.urlopen", return_value=Body()):
            with self.assertRaises(RuntimeError):
                clip_vision.fetch_model(progress=lambda _: None)
        self.assertEqual(list(clip_vision.model_path().parent.iterdir()), [])

    def scripted_archive(self, module, name="tiny.pt"):
        """A TorchScript archive of `module`, as OpenAI's weights come;
        skipped where this PyTorch can no longer write one."""
        path = self.dir / name
        try:
            with warnings.catch_warnings():
                warnings.simplefilter("ignore")
                torch.jit.save(torch.jit.script(module), str(path))
        except Exception as error:  # torch.jit gone or broken
            self.skipTest(f"torch.jit cannot write an archive here: {error}")
        return path

    def test_reads_weights_without_running_the_archive(self):
        class Block(torch.nn.Module):
            def __init__(self):
                super().__init__()
                self.proj = torch.nn.Linear(4, 3)
                self.scale = torch.nn.Parameter(torch.randn(3).half())

            def forward(self, x):
                return self.proj(x) * self.scale.float()

        class Net(torch.nn.Module):
            def __init__(self):
                super().__init__()
                self.blocks = torch.nn.Sequential(Block(), torch.nn.ReLU())
                self.embedding = torch.nn.Parameter(torch.randn(2, 5))
                # A view into a larger storage: offset and stride must hold.
                self.register_buffer("window", torch.arange(20, dtype=torch.float32).reshape(4, 5)[1:, ::2])

            def forward(self, x):
                return self.blocks(x)

        torch.manual_seed(0)
        net = Net().eval()
        weights = clip_vision.read_torchscript_weights(self.scripted_archive(net))
        expected = net.state_dict()
        self.assertEqual(sorted(weights), sorted(expected))
        for name, tensor in expected.items():
            self.assertEqual(weights[name].dtype, tensor.dtype, name)
            self.assertTrue(torch.equal(weights[name], tensor), name)

    def test_refuses_anything_but_weights(self):
        class Call:
            # What a malicious model file does: have pickle call a function.
            def __reduce__(self):
                return (os.getcwd, ())

        path = self.dir / "evil.pt"
        with zipfile.ZipFile(path, "w") as archive:
            archive.writestr("evil/data.pkl", pickle.dumps(Call(), protocol=2))
        with self.assertRaises(pickle.UnpicklingError):
            clip_vision.read_torchscript_weights(path)

    def test_a_file_that_is_no_archive(self):
        path = self.dir / "noise.pt"
        path.write_bytes(b"not a zip at all")
        with self.assertRaises((ValueError, zipfile.BadZipFile)):
            clip_vision.read_torchscript_weights(path)

    def test_a_picture_is_seen_at_preview_size(self):
        preview = clip_vision.as_preview(Image.new("RGB", (2000, 1000), (10, 120, 200)))
        self.assertEqual(preview.size, (360, 180))
        self.assertEqual(preview.mode, "RGB")
        self.assertEqual(clip_vision.as_preview(Image.new("RGBA", (100, 50))).size, (100, 50))

    def test_embed_sees_library_and_candidates_alike(self):
        big = self.image_file("kept.png", size=(1200, 800))
        thumb = self.image_file("candidate.png", size=(300, 200))
        pindb.add_image(self.db, kind="library", source="S", post_id="1", local_path=str(big))
        pindb.add_image(self.db, kind="candidate", source="S", post_id="2", thumb_path=str(thumb))
        self.db.commit()
        seen = []

        def fake_embed(model, images, batch_size=16):
            seen.extend(i.size for i in images)
            return np.ones((len(images), 4), dtype=np.float32) / 2

        args = argparse.Namespace(batch=16, again=False)
        with mock.patch.object(clip_vision, "load_model", return_value=None), \
                mock.patch.object(clip_vision, "embed", side_effect=fake_embed), mock.patch("builtins.print"):
            cli.cmd_embed(args, self.db)
            self.assertEqual(seen, [(360, 240), (300, 200)])  # the file made a preview; the preview as it is
            cli.cmd_embed(args, self.db)
            self.assertEqual(len(seen), 2, "vectors that exist are not made again")
            cli.cmd_embed(argparse.Namespace(batch=16, again=True), self.db)
            self.assertEqual(len(seen), 4, "--again makes every vector again")
        self.assertEqual(self.db.execute("SELECT COUNT(*) FROM embeddings").fetchone()[0], 2)


class Library(TempEnv):
    def fake_blairqt(self, rows):
        path = self.dir / "library.sqlite3"
        con = sqlite3.connect(path)
        con.execute("CREATE TABLE posts (id INTEGER PRIMARY KEY, source TEXT, post_id TEXT, file_path TEXT,"
                    " post_page_url TEXT, tags TEXT, rating TEXT)")
        con.executemany("INSERT INTO posts (source, post_id, file_path, post_page_url, tags, rating)"
                        " VALUES (?,?,?,?,?,?)", rows)
        con.commit()
        con.close()
        return path

    def test_imports_the_images_that_exist(self):
        picture = self.image_file("Danbooru_1.png")
        path = self.fake_blairqt([
            ("Danbooru", "1", str(picture), "https://d/posts/1", "a b", "g"),
            ("Danbooru", "2", str(self.dir / "gone.png"), "", "a", "g"),
            ("Danbooru", "3", str(self.dir / "clip.mp4"), "", "a", "g"),
        ])
        self.assertEqual(library.import_blairqt(self.db, path), (1, 2))
        self.assertEqual(library.import_blairqt(self.db, path), (0, 2))
        row = self.db.execute("SELECT kind, source, post_id, tags FROM images").fetchone()
        self.assertEqual(tuple(row), ("library", "Danbooru", "1", "a b"))

    def test_the_library_is_not_written(self):
        path = self.fake_blairqt([])
        before = path.read_bytes()
        library.import_blairqt(self.db, path)
        self.assertEqual(path.read_bytes(), before)

    def test_imports_a_folder(self):
        (self.dir / "sub").mkdir()
        self.image_file("one.jpg")
        self.image_file("sub/two.png")
        (self.dir / "notes.txt").write_text("x")
        (self.dir / ".hidden.png").write_bytes(b"")
        self.assertEqual(library.import_folder(self.db, self.dir), 2)

    def run_import(self, **options):
        args = argparse.Namespace(**{"blairqt": None, "folder": None, **options})
        with mock.patch("builtins.print"):
            cli.cmd_import(args, self.db)

    def test_the_command_takes_blairqt_from_where_it_is_told(self):
        picture = self.image_file("Danbooru_1.png")
        path = self.fake_blairqt([("Danbooru", "1", str(picture), "", "a", "g")])
        self.run_import(blairqt=str(path))
        self.assertEqual(self.db.execute("SELECT COUNT(*) FROM images").fetchone()[0], 1)

    def test_without_blairqt_the_command_exits_2(self):
        # The window reads exit code 2 as "ask for a folder".
        with mock.patch.object(library.paths, "blairqt_library", return_value=self.dir / "none.sqlite3"), \
                self.assertRaises(SystemExit) as stop:
            self.run_import()
        self.assertEqual(stop.exception.code, 2)

    def test_the_command_imports_a_folder_and_refuses_a_missing_one(self):
        self.image_file("one.jpg")
        self.run_import(folder=str(self.dir))
        self.assertEqual(self.db.execute("SELECT COUNT(*) FROM images").fetchone()[0], 1)
        with self.assertRaises(SystemExit) as stop:
            self.run_import(folder=str(self.dir / "missing"))
        self.assertNotEqual(stop.exception.code, 0)

    def test_reads_the_blacklist(self):
        conf = self.dir / "blairqt.conf"
        conf.write_text("[General]\ndownloadDir=/x\n\n[blacklist]\nglobal=ai-generated, AI_art\n\n"
                        "[blacklistPerSource]\nDanbooru=wip\nSafebooru=other\n")
        self.assertEqual(library.blairqt_blacklist("Danbooru", conf), {"ai-generated", "ai_art", "wip"})
        self.assertEqual(library.blairqt_blacklist("Danbooru", self.dir / "missing.conf"), set())


# B.LAIR_QT's library as its LibraryDatabase creates it (schema 2).
BLAIRQT_SCHEMA_SQL = """
CREATE TABLE posts (id INTEGER PRIMARY KEY AUTOINCREMENT, source TEXT NOT NULL, post_id TEXT NOT NULL,
  file_path TEXT NOT NULL UNIQUE, file_url TEXT, preview_url TEXT, rating TEXT, score INTEGER, width INTEGER,
  height INTEGER, source_url TEXT, post_page_url TEXT, tags TEXT, downloaded_at TEXT NOT NULL);
CREATE TABLE post_tags (post_id INTEGER NOT NULL, tag TEXT NOT NULL COLLATE NOCASE,
  PRIMARY KEY (tag, post_id)) WITHOUT ROWID;
PRAGMA user_version = 2;
"""


class Saving(TempEnv):
    def setUp(self):
        super().setUp()
        self.blairqt = self.dir / "library.sqlite3"
        con = sqlite3.connect(self.blairqt)
        con.executescript(BLAIRQT_SCHEMA_SQL)
        con.close()
        self.folder = self.dir / "Boorus"
        self.candidate = pindb.add_image(self.db, kind="candidate", source="Danbooru", post_id="77",
                                         thumb_path=str(self.image_file("thumb.jpg")), tags="a")
        self.db.commit()
        self.calls = []

    def fake_get(self, url, limiter):
        self.calls.append(url)
        if url.endswith("/posts/77.json"):
            return json.dumps({"id": 77, "file_url": "https://cdn/original/77.png", "file_ext": "png",
                               "tag_string": "cat smoking", "rating": "g", "score": 5, "source": "https://x/1",
                               "image_width": 640, "image_height": 480,
                               "media_asset": {"variants": [{"type": "180x180", "url": "https://cdn/180/77.jpg"}]}
                               }).encode()
        if url == "https://cdn/original/77.png":
            return b"PNG bytes"
        raise AssertionError(url)

    def blairqt_rows(self):
        con = sqlite3.connect(self.blairqt)
        try:
            posts = con.execute("SELECT source, post_id, file_path, tags, width, post_page_url FROM posts").fetchall()
            tags = con.execute("SELECT tag FROM post_tags ORDER BY tag").fetchall()
        finally:
            con.close()
        return posts, [t[0] for t in tags]

    def test_saves_the_original_into_both_libraries(self):
        with mock.patch.object(boorus, "get", side_effect=self.fake_get):
            path, registered = saving.save(self.db, self.candidate, self.folder, self.blairqt)
        self.assertTrue(registered)
        self.assertEqual(path, (self.folder / "Danbooru_77.png").resolve())
        self.assertEqual(path.read_bytes(), b"PNG bytes")
        self.assertFalse(list(self.folder.glob("*.part")))
        posts, tags = self.blairqt_rows()
        self.assertEqual(posts, [("Danbooru", "77", str(path), "cat smoking", 640, "https://danbooru.donmai.us/posts/77")])
        self.assertEqual(tags, ["cat", "smoking"])
        row = self.db.execute("SELECT kind, local_path, tags, width FROM images WHERE id = ?", (self.candidate,)).fetchone()
        self.assertEqual(tuple(row), ("library", str(path), "cat smoking", 640))
        with self.assertRaises(saving.SaveError):
            saving.save(self.db, self.candidate, self.folder, self.blairqt)

    def test_and_the_import_reads_it_back_without_a_copy(self):
        with mock.patch.object(boorus, "get", side_effect=self.fake_get):
            saving.save(self.db, self.candidate, self.folder, self.blairqt)
        self.assertEqual(library.import_blairqt(self.db, self.blairqt), (0, 0))
        self.assertEqual(self.db.execute("SELECT COUNT(*) FROM images").fetchone()[0], 1)

    def test_a_post_blairqt_has_is_not_downloaded_again(self):
        kept = self.image_file("Danbooru_77.jpg")
        con = sqlite3.connect(self.blairqt)
        con.execute("INSERT INTO posts (source, post_id, file_path, tags, downloaded_at)"
                    " VALUES ('Danbooru', '77', ?, 'a', 'x')", (str(kept),))
        con.commit()
        con.close()
        with mock.patch.object(boorus, "get", side_effect=self.fake_get):
            path, registered = saving.save(self.db, self.candidate, self.folder, self.blairqt)
        self.assertEqual((path, registered, self.calls), (kept, False, []))
        self.assertEqual(self.db.execute("SELECT kind FROM images").fetchone()[0], "library")

    def test_another_folder_and_no_blairqt(self):
        with mock.patch.object(boorus, "get", side_effect=self.fake_get):
            path, registered = saving.save(self.db, self.candidate, self.dir / "elsewhere", None)
        self.assertFalse(registered)
        self.assertTrue(path.is_file() and path.parent.name == "elsewhere")
        self.assertEqual(self.blairqt_rows(), ([], []))

    def test_an_unknown_blairqt_schema_is_not_touched(self):
        con = sqlite3.connect(self.blairqt)
        con.execute("PRAGMA user_version = 3")
        con.close()
        with mock.patch.object(boorus, "get", side_effect=self.fake_get), self.assertRaises(saving.SaveError):
            saving.save(self.db, self.candidate, self.folder, self.blairqt)
        self.assertEqual(self.calls, [], "nothing downloaded")
        self.assertEqual(self.db.execute("SELECT kind FROM images").fetchone()[0], "candidate")

    def test_file_names_as_blairqt_makes_them(self):
        self.assertEqual(saving.file_name("Danbooru", "12", "jpeg"), "Danbooru_12.jpeg")
        self.assertEqual(saving.file_name("My Site", "a/b", ""), "My_Site_a_b.jpg")


class Sync(TempEnv):
    def test_a_candidate_downloaded_in_blairqt_joins_the_library(self):
        candidate = pindb.add_image(self.db, kind="candidate", source="Danbooru", post_id="5", thumb_path="/t.jpg")
        picture = self.image_file("Danbooru_5.png")
        path = self.dir / "library.sqlite3"
        con = sqlite3.connect(path)
        con.executescript(BLAIRQT_SCHEMA_SQL)
        con.execute("INSERT INTO posts (source, post_id, file_path, tags, downloaded_at)"
                    " VALUES ('Danbooru', '5', ?, 'a', 'x')", (str(picture),))
        con.commit()
        con.close()
        self.assertEqual(library.import_blairqt(self.db, path), (1, 0))
        row = self.db.execute("SELECT id, kind, local_path FROM images").fetchone()
        self.assertEqual(tuple(row), (candidate, "library", str(picture)))

    def test_files_that_are_gone_are_forgotten(self):
        kept = self.image_file("kept.png")
        pindb.add_image(self.db, kind="library", source="folder", local_path=str(kept))
        pindb.add_image(self.db, kind="library", source="Danbooru", post_id="9", local_path=str(self.dir / "gone.png"))
        pindb.add_image(self.db, kind="candidate", source="Danbooru", post_id="10", thumb_path="/t.jpg")
        self.assertEqual(library.prune_missing(self.db), 1)
        self.assertEqual(self.db.execute("SELECT COUNT(*) FROM images").fetchone()[0], 2)


def post(post_id, tags="a", rating="g", ext="jpg", **extra):
    p = {"id": post_id, "tag_string": tags, "rating": rating, "file_ext": ext,
         "media_asset": {"variants": [{"type": "180x180", "url": f"https://cdn/180/{post_id}.jpg"},
                                      {"type": "360x360", "url": f"https://cdn/360/{post_id}.jpg",
                                       "width": 360, "height": 270}]}}
    p.update(extra)
    return p


class Booru(TempEnv):
    def test_distinctive_tags(self):
        kept = [["1girl", "rare_style", "cat"], ["1girl", "rare_style"], ["1girl", "cat"], ["solo_thing"]]
        counts = {"1girl": 7_000_000, "rare_style": 900, "cat": 200_000, "solo_thing": 50}
        self.assertEqual(boorus.distinctive_tags(kept, counts, set(), 5), ["rare_style", "cat"])
        self.assertEqual(boorus.distinctive_tags(kept, counts, {"rare_style"}, 5), ["cat"])

    def test_what_is_shown(self):
        self.assertTrue(boorus.acceptable(post(1), {"g", "s"}, set()))
        self.assertFalse(boorus.acceptable(post(1, rating="e"), {"g", "s"}, set()))
        self.assertFalse(boorus.acceptable(post(1, tags="a bad"), {"g"}, {"bad"}))
        self.assertFalse(boorus.acceptable(post(1, ext="mp4"), {"g"}, set()))
        self.assertFalse(boorus.acceptable(post(1, is_deleted=True), {"g"}, set()))
        self.assertEqual(boorus.preview_url(post(7)), ("https://cdn/360/7.jpg", 360, 270))
        self.assertIsNone(boorus.preview_url({"id": 1, "media_asset": {}}))

    def test_fetches_candidates(self):
        pindb.add_image(self.db, kind="library", source="Danbooru", post_id="1", local_path="/l1.png",
                        tags="rare_style cat")
        pindb.add_image(self.db, kind="library", source="Danbooru", post_id="2", local_path="/l2.png",
                        tags="rare_style cat")
        answers = {
            "tags.json": [{"name": "rare_style", "post_count": 900}, {"name": "cat", "post_count": 80_000}],
            "rare_style": [post(1, "rare_style"), post(10, "rare_style x"), post(11, "rare_style", rating="e")],
            "cat": [post(10, "cat"), post(12, "cat")],
        }
        requested = []

        def fake_get(url, limiter):
            requested.append(url)
            if "/tags.json" in url:
                return json.dumps(answers["tags.json"]).encode()
            if "/posts.json" in url:
                tag = url.split("tags=")[1].split("&")[0]
                return json.dumps(answers[tag]).encode()
            return b"\xff\xd8 preview"

        with mock.patch.object(boorus, "get", fake_get):
            added = boorus.fetch_candidates(self.db, 4, 20, {"g", "s"}, set(), log=lambda _: None)
        self.assertEqual(added, 2)  # 1 is already kept, 11 is explicit, 10 only once
        rows = self.db.execute("SELECT post_id, thumb_path, width FROM images WHERE kind = 'candidate'"
                               " ORDER BY post_id").fetchall()
        self.assertEqual([r[0] for r in rows], ["10", "12"])
        self.assertTrue(all(Path(r[1]).exists() for r in rows))
        self.assertEqual(rows[0][2], 360)
        self.assertFalse(any("/180/" in u for u in requested))


class Training(TempEnv):
    def test_labels(self):
        ids = {}
        for name, kind in [("kept", "library"), ("liked", "candidate"), ("waved", "candidate"),
                           ("unseen", "candidate"), ("kept_but_waved", "library")]:
            ids[name] = pindb.add_image(self.db, kind=kind, source="S", post_id=name)
            self.db.execute("INSERT INTO embeddings VALUES (?, 'm', ?)", (ids[name], pindb.to_blob(np.ones(4))))
        for name, verdict in [("liked", 1), ("waved", -1), ("kept_but_waved", -1)]:
            self.db.execute("INSERT INTO feedback VALUES (?, ?, 'now')", (ids[name], verdict))
        order, _, y, w = cli.training_set(self.db, "m")
        labels = {name: (y[order.index(i)], w[order.index(i)]) for name, i in ids.items()}
        self.assertEqual(labels["kept"], (1.0, 1.0))
        self.assertEqual(labels["liked"], (1.0, 1.0))
        self.assertEqual(labels["waved"], (0.0, 1.0))
        self.assertEqual(labels["kept_but_waved"], (0.0, 1.0))
        self.assertEqual(labels["unseen"], (0.0, cli.UNLABELLED_NEGATIVE_WEIGHT))

    def test_train_writes_the_model(self):
        x, y = two_tastes(n=40, dim=8)
        for i, (vector, label) in enumerate(zip(x, y)):
            image_id = pindb.add_image(self.db, kind="library" if label else "candidate", source="S", post_id=str(i))
            self.db.execute("INSERT INTO embeddings VALUES (?, ?, ?)",
                            (image_id, clip_vision.MODEL_NAME, pindb.to_blob(vector)))
        self.db.commit()
        with mock.patch("builtins.print"):
            cli.cmd_train(None, self.db)
        weights, bias, positives = self.db.execute("SELECT weights, bias, positives FROM taste").fetchone()
        self.assertEqual(len(pindb.from_blob(weights)), 8)
        self.assertEqual(positives, 40)
        self.assertEqual(self.db.execute("SELECT COUNT(*) FROM clusters").fetchone()[0], 2)


if __name__ == "__main__":
    unittest.main()
