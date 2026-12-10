# Working with the subproject branches

# English

The work is split in four topic branches, all of them started from `master`:

- `mouse`: mouse emulation (`MOUSE = QIMSI`, `QIMI`, `ICE`, `THOR`).
- `AY`: the QLIONT AY sound chip (`QLIONT_AY`) and the relocation of QSound above RAMTOP.
- `LEVEL2`: level 2 sub-directories on disk images and QXL.WIN, and the related fixes.
- `2nd_Screen`: Minerva soft reset with a second screen (F3 at the boot menu): the ROM init hook is armed again after the reset and the system variables are taken from MT.INF instead of $28000.

`devel` is an integration branch: it only receives merges of the four topic
branches. The topic branches are the source of truth, and nothing is edited
directly in `devel`.

## Creating `devel`

```bash
git checkout -b devel master
git merge --no-ff mouse
git merge --no-ff AY
git merge --no-ff LEVEL2
git merge --no-ff 2nd_Screen
git config rerere.enabled true   # git remembers how each conflict was solved
```

The expected conflicts are in `memaccess.c`, `src/emulator_init.c`,
`src/emulator_options.c`, `CHANGELOG.md` and `docs/sqlux.md`. They are solved
once in `devel`; with `rerere` they do not have to be solved again in later
merges.

## Changing one of the four and propagating it

```bash
git checkout mouse
# edit, commit
git push
git checkout devel
git merge mouse          # only brings the new commits of that branch
git push
```

Each merge into `devel` only brings what is new in that branch, and
`git log devel --first-parent` shows what came in from each subproject.

## Following what changes in each subproject

- `git log master..mouse` lists the commits that belong to the branch.
- `git diff master...mouse` shows the accumulated diff of the branch.
- `git diff devel mouse` shows if `devel` is behind a branch.

## If you fix something while on `devel`

Do it in the topic branch it belongs to. If it is already committed in
`devel`, `git cherry-pick <commit>` it into that branch and then merge that
branch into `devel` (git sees the change as already applied).

## When master moves

Run `git merge master` in each topic branch (or rebase them if you do not want
merge commits, but that rewrites history and needs `push --force-with-lease`),
and then merge them into `devel` again. Merge is recommended over rebase for
the topic branches, because they are already published.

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
"When master moves" (merge `master` in each topic branch, then merge them
again in `devel`).

### Branches with own changes, keeping the PR against upstream possible (e.g. `goldcard`)

Bring the upstream changes into the branch, and keep the own commits on top:

```bash
git fetch upstream
git checkout goldcard
git merge upstream/master             # or the upstream branch it was started from
# solve the conflicts if any, then:
git commit                            # if the merge stopped
git push origin goldcard
```

The branch keeps its own commits, and `git log upstream/master..goldcard`
shows only them, so a PR against upstream still contains only the own work. Do
it before opening the PR (and again if upstream moves while it is open) so it
can be merged without conflicts.

Use merge when the branch is already published or has a PR open. If nobody else
uses the branch and you want a linear history, `git rebase upstream/master`
followed by `git push --force-with-lease origin goldcard` also works, but it
rewrites the commits.

Check before pushing: `git diff upstream/master...goldcard --stat` must list
only the files that belong to the change.

---

# Español

El trabajo está dividido en cuatro ramas temáticas, todas creadas desde `master`:

- `mouse`: emulación del ratón (`MOUSE = QIMSI`, `QIMI`, `ICE`, `THOR`).
- `AY`: el chip de sonido AY del QLIONT (`QLIONT_AY`) y el rehubicado de QSound por encima de RAMTOP.
- `LEVEL2`: subdirectorios level 2 en imágenes de disco y QXL.WIN, y los arreglos relacionados.
- `2nd_Screen`: reinicio suave de Minerva con segunda pantalla (F3 en el menú de arranque): el gancho de inicio de la ROM se rearma tras el reset y las variables del sistema se toman de MT.INF en vez de $28000.

`devel` es una rama de integración: solo recibe merges de las cuatro ramas
temáticas. Las ramas temáticas son la fuente de verdad y en `devel` no se
edita nada directamente.

## Crear `devel`

```bash
git checkout -b devel master
git merge --no-ff mouse
git merge --no-ff AY
git merge --no-ff LEVEL2
git merge --no-ff 2nd_Screen
git config rerere.enabled true   # git recuerda cómo resolviste cada conflicto
```

Los conflictos esperables están en `memaccess.c`, `src/emulator_init.c`,
`src/emulator_options.c`, `CHANGELOG.md` y `docs/sqlux.md`. Se resuelven una
vez en `devel`; con `rerere` no hay que repetirlos en merges posteriores.

## Cambiar una de las cuatro y propagarlo

```bash
git checkout mouse
# editar, commit
git push
git checkout devel
git merge mouse          # solo trae los commits nuevos de esa rama
git push
```

Cada merge a `devel` solo trae lo nuevo de esa rama, y
`git log devel --first-parent` muestra qué entró de cada subproyecto.

## Controlar qué cambia en cada subproyecto

- `git log master..mouse` lista los commits propios de la rama.
- `git diff master...mouse` muestra el diff acumulado de la rama.
- `git diff devel mouse` te dice si `devel` va por detrás de una rama.

## Si arreglas algo estando en `devel`

Hazlo en la rama temática que le corresponda. Si ya lo has commiteado en
`devel`, haz `git cherry-pick <commit>` en esa rama y luego `git merge` de esa
rama en `devel` (git lo detecta como ya aplicado).

## Cuando master avance

Haz `git merge master` en cada rama temática (o rebase si no quieres commits de
merge, pero eso reescribe la historia y exige `push --force-with-lease`), y
después vuelve a fusionarlas en `devel`. Se recomienda merge y no rebase en las
ramas temáticas, porque ya están publicadas.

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
sigue "Cuando master avance" (merge de `master` en cada rama temática y después
volver a fusionarlas en `devel`).

### Ramas con cambios propios, manteniendo posible el PR contra upstream (p.e. `goldcard`)

Trae los cambios de upstream a la rama y deja los commits propios encima:

```bash
git fetch upstream
git checkout goldcard
git merge upstream/master             # o la rama de upstream de la que partió
# resuelve los conflictos si hay, y entonces:
git commit                            # si el merge se detuvo
git push origin goldcard
```

La rama conserva sus commits, y `git log upstream/master..goldcard` muestra
solo esos, así que un PR contra upstream sigue conteniendo únicamente el
trabajo propio. Hazlo antes de abrir el PR (y otra vez si upstream avanza con
el PR abierto) para que se pueda fusionar sin conflictos.

Usa merge si la rama ya está publicada o tiene un PR abierto. Si nadie más usa
la rama y quieres historia lineal, `git rebase upstream/master` seguido de
`git push --force-with-lease origin goldcard` también vale, pero reescribe los
commits.

Comprueba antes de subir: `git diff upstream/master...goldcard --stat` debe
listar solo los ficheros propios del cambio.
