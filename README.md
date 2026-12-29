# pkg-config file mangler

The main idea is to take a pkg-config file and merge all the `.private` entries
with their non `.private` counterparts.

## Why

Why is this a thing you ask? Well, if one wants to link statically, this is an
easy way to guarantee you catch all the dependencies correctly and don't have
to modify existing build-systems.

But wait you say, why not just use `pkg-config --static --cflags --ldflags --libs`?

Well this may include dependencies, especially from system libraries, to which
we may not have access to the static libraries.

The idea here is, copy the libraries you need to a different location, modify
them, and then use them instead of the originals. Of course this is not the
way one should do things, but sometimes taking a shortcut is the fastest way
to go...

## Build

We use [meson](https://mesonbuild.com/) to build the project, so it is straight
forward.

```bash
meson setup --prefix=$HOME/.local /tmp/build
meson compile -C /tmp/build install
```


## Usage

```bash
$ for f in $(ls); do pkgconf-mangle -m -r -i $f; done
```