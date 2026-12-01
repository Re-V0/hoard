[← HOARD](../README.md)

# How it works

Two halves that share one SQLite file:

- **ml/** (Python) – fetches candidates from the booru sites, learns which
  tags go together and trains the taste model on the pictures' tags: a
  logistic regression and k-means, written out in numpy. With the **CLIP
  add-on** it also looks at the pictures (below).
- **app/** (C++20, Qt 6) – the board itself: masonry columns, ranking,
  "more like this", likes and "not for me". It does no ML of its own, only
  dot products over the vectors the Python half stored.

[`schema.sql`](../schema.sql) is the contract between them.

## How it ranks

1. **Candidates.** The tags most typical of what you keep – frequent in
   your library, rare on the site – are searched on the chosen sites, one
   API call a second, and a third of the searches go to related tags not
   searched yet (the tag network, below). Only ratings g and s by default
   (`--ratings`), and the blacklists apply.
2. **Tag space.** Every picture becomes the set of its tags, a rare tag
   weighing more than a common one (idf), as a unit vector. Pictures with
   the same kind of tags point the same way. (Squeezed into the tag
   network's few dimensions, tags predicted taste worse: AUC 0.75-0.83.)
3. **Taste.** A logistic regression learns from those vectors what you
   keep: the library and your likes are positive, "not for me" negative,
   and the candidates nobody judged weakly negative. Its score on pictures
   it did not learn from is in the status bar.
4. **Interests.** k-means splits what you keep into a few groups, so that a
   big interest does not drown a small one: the feed takes turns between
   them.
5. **The feed** orders candidates by taste score and closeness to an
   interest, gives every fifth place to something less certain, drawn
   from the lower half - a new draw at every Refresh, the same one in
   between - so that it does not close in on itself, and leaves out
   copies of what you keep and of other suggestions (above).
6. **More like this** gives the nearest pictures (by look with the add-on,
   by tags without), pictures exactly as near in a drawn order. Every fifth
   place goes to a picture further away that shares at least a quarter of
   the clicked one's generic tags (those on 5 % of all pictures, like 1girl
   or hat): the same kind of picture, not something unrelated, and not more
   of the very same either. The more of them it shares, the likelier. (Half
   left about 40 pictures of 760 to draw from; one shared tag, nearly all.)

**With the add-on**, CLIP's vision transformer
(`ml/hoard_ml/clip_vision.py`, OpenAI's weights) also turns each picture
into a vector of what it looks like. It sees every picture at the size of a
Danbooru preview: candidates are previews already, and a picture of the
library is scaled to one first - otherwise it would partly learn that kept
pictures are sharper. Those vectors serve "more like this", descriptions,
duplicates and the tags of pictures without any; taste stays on tags.

## The tag network

`ml/hoard_ml/tagnet.py` learns which tags go together: how often two tags
are on the same picture, as positive pointwise mutual information (with
pairs seen only once or twice weighed down), factored into a vector per
tag - GloVe's idea, for tags. Danbooru's related tags for the user's most
typical ones (asked once per tag, a few each "Find new", kept) are added
in, so that what one picture here says is weighed against the whole site.

It is used where it adds something, measured on held-out pictures:

- **Finding new tags.** A third of the searches of "Find new" go to tags
  close to the user's most typical ones that HOARD has not searched yet,
  and that are specific enough on the site (from bloodborne and hat:
  tricorne, lady_maria). The rest repeat the usual tags less.
- **Related tags** for a picture, under the right click.
- **Tags for pictures without any** (from folders; with the CLIP add-on):
  the tags of the closest tagged pictures in CLIP's space, kept when
  enough of them agree and when they fit the others. Tried on pictures that
  have tags: about 57 % of the guessed tags are right and a third of the
  real ones are found. Those pictures then take part in taste like any.

Its vectors are not what taste is learnt on: they lose too much (above);
the pictures' full tag sets are.

## The CLIP weights

They are OpenAI's, downloaded after asking, not shipped, and checked against
their SHA-256. They come as a TorchScript archive, which is read without
`torch.jit`: only the numbers are taken out, by a pickle reader that refuses
anything else, so the file runs no code and loads on any Python. Licences and
what OpenAI's model card asks are in [NOTICE.md](../NOTICE.md).
