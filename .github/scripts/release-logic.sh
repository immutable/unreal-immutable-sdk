#!/usr/bin/env bash
# Release logic shared by the workflows, tested by test-release-logic.sh. It never uses the network.
#   release-logic.sh bump <X.Y.Z> <patch|minor>
#   release-logic.sh set-uplugin-version <file> <X.Y.Z>
#   release-logic.sh previous-tag <audience|passport> <tag>   tag names on stdin, one per line (git ls-remote output works)
#   release-logic.sh range-start <audience|passport> <tag>    like previous-tag, but the root commit when there is none
#   release-logic.sh has-tag <audience|passport> <tag>        tag names on stdin, succeeds when that tag is in the list
#   release-logic.sh series                                   label names on stdin, prints audience, passport or none
#   release-logic.sh audience-labels <branch>                 changed paths on stdin, prints the labels a merged PR gets
#   release-logic.sh notes <X.Y.Z>                            changelog on stdin, prints the Audience release notes
set -euo pipefail

semver_re='^[0-9]+\.[0-9]+\.[0-9]+$'

die() { echo "release-logic: $*" >&2; exit 1; }

# Only plain vX.Y.Z (passport) and audience/vX.Y.Z tags count. 0.1.0, v0.3.0.alpha and the like are ignored.
tag_pattern() {
  case $1 in
    audience) echo '^audience/v[0-9]+\.[0-9]+\.[0-9]+$' ;;
    passport) echo '^v[0-9]+\.[0-9]+\.[0-9]+$' ;;
    *) die "unknown series '$1', use audience or passport" ;;
  esac
}

bump() {
  local current=$1 kind=$2 major minor patch
  [[ $current =~ $semver_re ]] || die "'$current' is not X.Y.Z"
  IFS=. read -r major minor patch <<<"$current"
  case $kind in
    patch) patch=$((10#$patch + 1)) ;;
    minor) minor=$((10#$minor + 1)); patch=0 ;;
    *) die "upgrade type must be patch or minor, not '$kind'" ;;
  esac
  echo "$((10#$major)).$((10#$minor)).$patch"
}

set_uplugin_version() {
  local file=$1 version=$2 tmp
  [[ $version =~ $semver_re ]] || die "'$version' is not X.Y.Z"
  tmp=$(mktemp)
  jq --tab --arg v "$version" '.VersionName = $v' "$file" >"$tmp"
  cat "$tmp" >"$file"
  rm -f "$tmp"
}

# Tag names come as plain names or as git ls-remote lines, so drop everything up to refs/tags/.
bare_tags() { sed -E 's#^.*refs/tags/##'; }

# The closest lower version of the same series, by version order and never by tag date.
previous_tag() {
  local pattern current=$2
  pattern=$(tag_pattern "$1")
  [[ $current =~ $pattern ]] || die "'$current' is not a $1 tag"
  { bare_tags | grep -E "$pattern" || true; echo "$current"; } |
    LC_ALL=C sort -V | uniq |
    awk -v c="$current" '$0 == c { if (prev != "") print prev; exit } { prev = $0 }'
}

range_start() {
  local previous
  previous=$(previous_tag "$@")
  if [[ -n $previous ]]; then
    echo "$previous"
  else
    git rev-list --max-parents=0 HEAD | tail -n 1
  fi
}

# A version whose tag is missing was never released, whatever other tags exist.
has_tag() {
  local pattern tags
  pattern=$(tag_pattern "$1")
  [[ $2 =~ $pattern ]] || die "'$2' is not a $1 tag"
  tags=$(bare_tags)
  grep -Fxq -- "$2" <<<"$tags"
}

# One pull request releases one plugin. GitHub's contains() ignores case, so labels are compared the same way.
series() {
  local line audience=false passport=false
  while IFS= read -r line || [[ -n $line ]]; do
    line=$(printf '%s' "$line" | tr '[:upper:]' '[:lower:]')
    case $line in
      audience-release) audience=true ;;
      release) passport=true ;;
    esac
  done
  if [[ $audience == true && $passport == true ]]; then
    die "the pull request has both release and audience-release labels"
  elif [[ $audience == true ]]; then
    echo audience
  elif [[ $passport == true ]]; then
    echo passport
  else
    echo none
  fi
}

# A pull request that changes Plugins/ImmutableAudience/ gets audience-<kind> from its branch prefix, and audience-only
# too when it changes no v1 file. v1 notes skip audience-only, Audience notes list every audience-<kind>, so a pull
# request that changes both plugins is in both. The list below holds what is not v1, so a new root folder counts as v1.
audience_labels() {
  local branch=$1 path audience=false v1=false kind
  while IFS= read -r path || [[ -n $path ]]; do
    case $path in
      '') ;;
      Plugins/ImmutableAudience/*) audience=true ;;
      Plugins/*|Samples/*|Tests/*|.github/*|.gitignore|CODEOWNERS|CPPLINT.cfg|LICENSE|README.md) ;;
      *) v1=true ;;
    esac
  done
  [[ $audience == true ]] || return 0
  # Same prefixes as .github/pr-labeler/config.yml, which labels v1.
  case $branch in
    feat/*) kind=feature ;;
    fix/*) kind=fix ;;
    perf/*) kind=performance ;;
    docs/*) kind=docs ;;
    *) kind=chore ;;
  esac
  echo "audience-$kind"
  [[ $v1 == true ]] || echo audience-only
}

notes() {
  local version=$1 body tick='`'
  [[ $version =~ $semver_re ]] || die "'$version' is not X.Y.Z"
  printf 'Install from the attached %sImmutableAudience-%s.zip%s, not from Source code (zip). Steps are in the plugin README.\n\n' "$tick" "$version" "$tick"
  body=$(cat)
  if [[ -n ${body//[[:space:]]/} ]]; then
    printf '%s\n' "$body"
  else
    echo "No pull requests with an audience-* label in this range."
  fi
}

cmd=${1:-}
[[ -n $cmd ]] || die "missing command"
shift
case $cmd in
  bump) [[ $# -eq 2 ]] || die "usage: bump <X.Y.Z> <patch|minor>"; bump "$@" ;;
  set-uplugin-version) [[ $# -eq 2 ]] || die "usage: set-uplugin-version <file> <X.Y.Z>"; set_uplugin_version "$@" ;;
  previous-tag) [[ $# -eq 2 ]] || die "usage: previous-tag <audience|passport> <tag>"; previous_tag "$@" ;;
  range-start) [[ $# -eq 2 ]] || die "usage: range-start <audience|passport> <tag>"; range_start "$@" ;;
  has-tag) [[ $# -eq 2 ]] || die "usage: has-tag <audience|passport> <tag>"; has_tag "$@" ;;
  series) series ;;
  audience-labels) [[ $# -eq 1 ]] || die "usage: audience-labels <branch>"; audience_labels "$@" ;;
  notes) [[ $# -eq 1 ]] || die "usage: notes <X.Y.Z>"; notes "$@" ;;
  *) die "unknown command '$cmd'" ;;
esac
