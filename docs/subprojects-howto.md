# Working with the subproject branches

# English

The work is split in topic branches, all started from `master`:

- `goldcard`: the CPU of the accelerators (`CPU_TIMING = 68000` and `68020`).
- `hardware-fix`: fixes to the emulation of the hardware. It is always linear, see "When master moves".
- `mdv-native`: microdrive cartridge images in `DEVICE = name,file,native`.

And two more are made from them:

- `devel`: the sum of `goldcard`, `hardware-fix` and `mdv-native`.
- `mcp-bridge`: `devel` plus the MCP server and its profiler, for automated tests.

The branch `expansions` (the expansion cards, the Trump Card and `QICTMODULE`) is
already in upstream, so it is in `master` and was deleted.

`devel` is an integration branch: it only receives merges of `master` and the
topic branches. The topic branches are the source of truth, and nothing is edited
directly in `devel`, except this file.

## Creating `devel`

```bash
git checkout -b devel master
git merge --no-ff goldcard
git merge --no-ff hardware-fix
git merge --no-ff mdv-native
git config rerere.enabled true   # git remembers how each conflict was solved
```

The expected conflicts are in `memaccess.c`, `src/emulator_init.c`,
`src/emulator_options.c`, `CHANGELOG.md` and `docs/sqlux.md`. They are solved
once in `devel`; with `rerere` they do not have to be solved again in later
merges.

## Changing a topic branch and propagating it

```bash
git checkout hardware-fix
# edit, commit
git push
git checkout devel
git merge hardware-fix   # only brings the new commits of that branch
git push
git checkout mcp-bridge
git merge devel
git push
```

This file is only in `devel`; it was removed from `mcp-bridge`. When it has
changed, `git merge devel` stops there with "deleted by us / modify/delete".
Keep it removed:

```bash
git rm docs/subprojects-howto.md
git commit --no-edit
```

Each merge into `devel` only brings what is new in that branch, and
`git log devel --first-parent` shows what came in from each subproject.

## Following what changes in each subproject

- `git log master..hardware-fix` lists the commits that belong to the branch.
- `git diff master...hardware-fix` shows the accumulated diff of the branch.
- `git diff devel hardware-fix` shows if `devel` is behind a branch.

## If you fix something while on `devel`

Do it in the topic branch it belongs to. If it is already committed in
`devel`, `git cherry-pick <commit>` it into that branch and then merge that
branch into `devel` (git sees the change as already applied).

## When master moves

First update `master` (see "When upstream changes"). Then there are two cases.

`hardware-fix`, and any branch that is going to be a PR against upstream, are
rebased. Upstream takes the PRs with "Rebase and merge", and that is not
possible if the branch has merge commits, so never run `git merge master` there:

```bash
git checkout hardware-fix
git rebase master
git log --oneline --merges master..hardware-fix   # must be empty
git push --force-with-lease origin hardware-fix
```

The other branches can take `git merge master`, but they have to be made linear
before they become a PR.

After that, in `devel`, merge `master` and then the topic branches. `devel`
still has the old commits of a rebased branch: if the merge stops, the
conflicts are only between the two copies of the same change, and
`git diff HEAD` has to show only what is new.

## When upstream takes one of the branches

The commits in `master` are copies with other hashes, so merging `master` in
`devel` gives many false conflicts. If the contents are the same, they are
avoided with the old branch, that shares its history with `devel`:

```bash
git diff BRANCH master          # must be empty, otherwise do not go on
git checkout devel
git merge BRANCH                # brings what was still missing
git merge -s ours master        # only marks master as merged
git branch -D BRANCH
```

## When upstream changes

The remote `upstream` is `SinclairQL/sQLux`, `origin` is the own fork.

### Branches without own changes (`master`, or any branch that is a plain copy of upstream)

Nothing has to be merged, the branch only moves forward:

```bash
git fetch upstream
git checkout master
git merge --ff-only upstream/master   # fails instead of creating a merge commit if master has diverged
git push origin master
```

`--ff-only` is the safety net: if it refuses, the branch has commits that are
not in upstream and it is not the case of this scenario.

`devel` is not a plain copy (it has the merges of the topic branches), so it is
not fast-forwarded: first update `master` as above, then follow
"When master moves".

### Branches with own changes, keeping the PR against upstream possible (e.g. `hardware-fix`)

Put the own commits on top of upstream, without merge commits:

```bash
git fetch upstream
git checkout hardware-fix
git rebase upstream/master            # or the upstream branch it was started from
# solve the conflicts if any, git add, and then: git rebase --continue
git push --force-with-lease origin hardware-fix
```

`git log upstream/master..hardware-fix` shows only the own commits. Do it before
opening the PR, and again if upstream moves while it is open.

Check before pushing: `git diff upstream/master...hardware-fix --stat` must list
only the files that belong to the change.

---

# Español

El trabajo está dividido en ramas temáticas, todas creadas desde `master`:

- `goldcard`: la CPU de las aceleradoras (`CPU_TIMING = 68000` y `68020`).
- `hardware-fix`: arreglos de la emulación del hardware. Siempre es lineal, ver "Cuando master avance".
- `mdv-native`: imágenes de cartuchos de microdrive en `DEVICE = nombre,fichero,native`.

Y otras dos se hacen a partir de ellas:

- `devel`: la suma de `goldcard`, `hardware-fix` y `mdv-native`.
- `mcp-bridge`: `devel` más el servidor MCP y su perfilador, para pruebas automáticas.

La rama `expansions` (las tarjetas de expansión, la Trump Card y `QICTMODULE`) ya
está en upstream, así que está en `master` y se ha borrado.

`devel` es una rama de integración: solo recibe merges de `master` y de las ramas
temáticas. Las ramas temáticas son la fuente de verdad y en `devel` no se
edita nada directamente, salvo este fichero.

## Crear `devel`

```bash
git checkout -b devel master
git merge --no-ff goldcard
git merge --no-ff hardware-fix
git merge --no-ff mdv-native
git config rerere.enabled true   # git recuerda cómo resolviste cada conflicto
```

Los conflictos esperables están en `memaccess.c`, `src/emulator_init.c`,
`src/emulator_options.c`, `CHANGELOG.md` y `docs/sqlux.md`. Se resuelven una
vez en `devel`; con `rerere` no hay que repetirlos en merges posteriores.

## Cambiar una rama temática y propagarlo

```bash
git checkout hardware-fix
# editar, commit
git push
git checkout devel
git merge hardware-fix   # solo trae los commits nuevos de esa rama
git push
git checkout mcp-bridge
git merge devel
git push
```

Este fichero solo está en `devel`; en `mcp-bridge` se ha quitado. Cuando haya
cambiado, `git merge devel` se parará ahí con "modificar/borrar". Déjalo
quitado:

```bash
git rm docs/subprojects-howto.md
git commit --no-edit
```

Cada merge a `devel` solo trae lo nuevo de esa rama, y
`git log devel --first-parent` muestra qué entró de cada subproyecto.

## Controlar qué cambia en cada subproyecto

- `git log master..hardware-fix` lista los commits propios de la rama.
- `git diff master...hardware-fix` muestra el diff acumulado de la rama.
- `git diff devel hardware-fix` te dice si `devel` va por detrás de una rama.

## Si arreglas algo estando en `devel`

Hazlo en la rama temática que le corresponda. Si ya lo has commiteado en
`devel`, haz `git cherry-pick <commit>` en esa rama y luego `git merge` de esa
rama en `devel` (git lo detecta como ya aplicado).

## Cuando master avance

Primero actualiza `master` (ver "Cuando cambia upstream"). Después hay dos casos.

`hardware-fix`, y cualquier rama que vaya a ser un PR contra upstream, se
actualiza con rebase. Upstream integra los PR con "Rebase and merge", y eso no es
posible si la rama tiene commits de merge, así que nunca hagas ahí
`git merge master`:

```bash
git checkout hardware-fix
git rebase master
git log --oneline --merges master..hardware-fix   # debe salir vacío
git push --force-with-lease origin hardware-fix
```

Las demás ramas admiten `git merge master`, pero habrá que hacerlas lineales
antes de convertirlas en un PR.

Después, en `devel`, fusiona `master` y luego las ramas temáticas. `devel`
conserva los commits antiguos de una rama rebasada: si el merge se para, los
conflictos son solo entre las dos copias del mismo cambio, y `git diff HEAD` debe
mostrar únicamente lo nuevo.

## Cuando upstream integra una de las ramas

Los commits de `master` son copias con otros hashes, así que fusionar `master` en
`devel` da muchos conflictos falsos. Si el contenido es el mismo, se evitan con la
rama antigua, que comparte historia con `devel`:

```bash
git diff RAMA master            # debe salir vacío; si no, no sigas
git checkout devel
git merge RAMA                  # trae lo que aún faltase
git merge -s ours master        # solo marca master como fusionado
git branch -D RAMA
```

## Cuando cambia upstream

El remoto `upstream` es `SinclairQL/sQLux`, `origin` es el fork propio.

### Ramas sin cambios propios (`master`, o cualquier rama que sea copia de upstream)

No hay nada que fusionar, la rama solo avanza:

```bash
git fetch upstream
git checkout master
git merge --ff-only upstream/master   # falla en vez de crear un merge si master ha divergido
git push origin master
```

`--ff-only` es la red de seguridad: si se niega, la rama tiene commits que no
están en upstream y no es el caso de este escenario.

`devel` no es una copia (tiene los merges de las ramas temáticas), así que no
se avanza con fast-forward: primero actualiza `master` como arriba y luego
sigue "Cuando master avance".

### Ramas con cambios propios, manteniendo posible el PR contra upstream (p.e. `hardware-fix`)

Pon los commits propios encima de upstream, sin commits de merge:

```bash
git fetch upstream
git checkout hardware-fix
git rebase upstream/master            # o la rama de upstream de la que partió
# resuelve los conflictos si hay, git add, y entonces: git rebase --continue
git push --force-with-lease origin hardware-fix
```

`git log upstream/master..hardware-fix` muestra solo los commits propios. Hazlo
antes de abrir el PR, y otra vez si upstream avanza con el PR abierto.

Comprueba antes de subir: `git diff upstream/master...hardware-fix --stat` debe
listar solo los ficheros propios del cambio.
