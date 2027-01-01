#!/usr/bin/env bash
# 一键把 ~/ztl/kernel-7.3.8 的全部工作树文件镜像同步并推送到 github-1436/rk3568 的 kernel-7.3.8/ 目录。
set -Eeuo pipefail

OWNER="github-1436"
REPO="rk3568"
BRANCH="main"
SNAPSHOT_NAME="kernel-7.3.8"
SRC="${KERNEL_SRC:-$HOME/ztl/kernel-7.3.8}"
WORK="${RK3568_REPO_DIR:-$HOME/rk3568-push-repo}"
SSH_KEY="${RK3568_SSH_KEY:-$HOME/.ssh/id_ed25519}"
TOKEN_FILE="${RK3568_TOKEN_FILE:-$HOME/.config/rk3568/github-token}"
REMOTE_HTTPS="https://github.com/${OWNER}/${REPO}.git"
REMOTE_SSH="git@github.com:${OWNER}/${REPO}.git"
TOTAL_STEPS=6
STEP=0
ASKPASS=""

if [ -t 1 ]; then
  BOLD=$'\033[1m'
  CYAN=$'\033[1;36m'
  GREEN=$'\033[1;32m'
  YELLOW=$'\033[1;33m'
  RED=$'\033[1;31m'
  RESET=$'\033[0m'
else
  BOLD=""
  CYAN=""
  GREEN=""
  YELLOW=""
  RED=""
  RESET=""
fi

step() {
  STEP=$((STEP + 1))
  printf '\n%s[%d/%d] %s%s\n' "$CYAN" "$STEP" "$TOTAL_STEPS" "$1" "$RESET"
}
info() { printf '    %s\n' "$1"; }
ok() { printf '    %s✔ %s%s\n' "$GREEN" "$1" "$RESET"; }
warn() { printf '    %s! %s%s\n' "$YELLOW" "$1" "$RESET" >&2; }
die() { printf '\n%s[错误] %s%s\n' "$RED" "$1" "$RESET" >&2; exit 1; }
cleanup() { if [ -n "${ASKPASS:-}" ]; then rm -f -- "$ASKPASS"; fi; }
trap cleanup EXIT
trap 'code=$?; printf "\n%s[错误] 第 %s 行命令失败（退出码 %s）：%s%s\n" "$RED" "$LINENO" "$code" "$BASH_COMMAND" "$RESET" >&2' ERR

usage() {
  cat <<'EOF'
用法: bash ~/ztl/kernel-7.3.8/rk3568-push.sh

把 ~/ztl/kernel-7.3.8 下的全部工作树文件（包括被 .gitignore 忽略的文件）
镜像同步到 github-1436/rk3568 的 kernel-7.3.8/ 目录，然后提交并推送到 main。
源码自带的 .git 元数据不会上传；没有变化时不会创建空提交。

首次运行会在 ~/rk3568-push-repo 克隆仓库，之后只做增量同步。
该本地仓库由脚本管理，请不要手工修改；Git 本身不记录空目录。

推送认证（二选一，脚本优先使用 PAT）:
  1. 专用 SSH Deploy key（推荐）
     脚本默认复用已授权的 ~/.ssh/id_ed25519；若不存在会自动生成专用密钥。
     把提示输出的公钥添加到：
       https://github.com/github-1436/rk3568/settings/keys
     勾选 Allow write access 后重新运行。
  2. GitHub Fine-grained PAT（只需本仓库 Contents: Read and write）
     export GITHUB_TOKEN=你的token 后运行；
     或把 token 写入 ~/.config/rk3568/github-token（权限 600）。
     token 不会写入 Git 配置或仓库。

可选环境变量:
  KERNEL_SRC=...         源码目录（默认 ~/ztl/kernel-7.3.8）
  RK3568_REPO_DIR=...    本地工作仓库（默认 ~/rk3568-push-repo）
  RK3568_SSH_KEY=...     SSH 私钥（默认 ~/.ssh/id_ed25519）
  RK3568_TOKEN_FILE=...  PAT 文件（默认 ~/.config/rk3568/github-token）
  RK3568_COMMIT_MSG=...  自定义提交说明（默认 Update kernel-7.3.8 snapshot <时间>）
EOF
}

if [ "${1:-}" = "--help" ] || [ "${1:-}" = "-h" ]; then
  usage
  exit 0
fi
if [ "$#" -gt 0 ]; then
  die "未知参数: $1（用 --help 查看用法）"
fi

if [ "$(id -u)" -eq 0 ]; then
  die "请不要用 root/sudo 运行，请用普通用户 user 直接执行：bash ~/ztl/kernel-7.3.8/rk3568-push.sh"
fi

printf '%s\n' "${BOLD}=== rk3568: 提交并推送 $SNAPSHOT_NAME ===${RESET}"
printf '    源码: %s\n' "$SRC"
printf '    本地工作仓库: %s\n' "$WORK"
printf '    远程: %s (分支 %s)\n' "$REMOTE_HTTPS" "$BRANCH"

step "检查运行环境"
[ -d "$SRC" ] || die "源码目录不存在: $SRC"
for cmd in git rsync ssh ssh-keygen; do
  command -v "$cmd" >/dev/null 2>&1 || die "缺少命令: $cmd"
done
case "$WORK/" in
  "$SRC/"*) die "本地工作仓库不能放在源码目录内部: $WORK" ;;
esac
case "$SRC/" in
  "$WORK/"*) die "源码目录不能放在本地工作仓库内部: $SRC" ;;
esac
if [ -e "$WORK" ] && [ ! -d "$WORK/.git" ]; then
  if [ -n "$(find "$WORK" -mindepth 1 -maxdepth 1 -print -quit 2>/dev/null || true)" ]; then
    die "工作目录存在但不是 Git 仓库且非空: $WORK"
  fi
fi
info "当前用户: $(id -un)    主机: $(hostname)"
ok "环境检查通过"

step "检查 GitHub 推送授权"
TOKEN=""
AUTH_MODE=""
if [ -n "${GITHUB_TOKEN:-}" ]; then
  TOKEN="$GITHUB_TOKEN"
  AUTH_MODE="token"
  ok "使用环境变量 GITHUB_TOKEN（HTTPS 推送）"
elif [ -f "$TOKEN_FILE" ]; then
  TOKEN="$(tr -d '\r\n' < "$TOKEN_FILE")"
  [ -n "$TOKEN" ] || die "令牌文件为空: $TOKEN_FILE"
  AUTH_MODE="token"
  ok "使用令牌文件（HTTPS 推送）"
else
  if [ ! -f "$SSH_KEY" ]; then
    info "未找到专用 SSH 密钥，正在生成: $SSH_KEY"
    mkdir -p "$(dirname "$SSH_KEY")"
    chmod 700 "$(dirname "$SSH_KEY")"
    ssh-keygen -q -t ed25519 -N "" -C "rk3568-push-script" -f "$SSH_KEY"
    chmod 600 "$SSH_KEY"
    chmod 644 "$SSH_KEY.pub"
  else
    chmod 600 "$SSH_KEY" 2>/dev/null || true
  fi
  if [ ! -f "$SSH_KEY.pub" ]; then
    ssh-keygen -y -f "$SSH_KEY" > "$SSH_KEY.pub"
    chmod 644 "$SSH_KEY.pub"
  fi
  ssh_out="$(ssh -i "$SSH_KEY" -o IdentitiesOnly=yes -o BatchMode=yes -o ConnectTimeout=15 -o StrictHostKeyChecking=accept-new -T git@github.com 2>&1 || true)"
  if printf '%s\n' "$ssh_out" | grep -q "successfully authenticated"; then
    AUTH_MODE="ssh"
    ok "专用 SSH 密钥已授权，可使用 SSH 推送"
  else
    printf '\n%s需要先授权 SSH 公钥%s\n' "$YELLOW" "$RESET"
    printf '请将下面公钥添加到 GitHub 的 Deploy keys，并勾选 Allow write access：\n'
    printf '  https://github.com/%s/%s/settings/keys\n\n' "$OWNER" "$REPO"
    cat "$SSH_KEY.pub"
    printf '\n添加完成后重新运行: bash %s\n' "$0"
    printf '也可以改用 PAT：export GITHUB_TOKEN=... 后重跑，或写入 %s\n' "$TOKEN_FILE"
    exit 2
  fi
fi

step "准备本地工作仓库"
if [ ! -d "$WORK/.git" ]; then
  info "首次运行：从 GitHub 克隆公开仓库（约 280MB，请稍候）..."
  git clone --progress --origin origin "$REMOTE_HTTPS" "$WORK"
else
  info "使用已有本地工作仓库"
fi
cd "$WORK"
if git remote get-url origin >/dev/null 2>&1; then
  git remote set-url origin "$REMOTE_HTTPS"
else
  git remote add origin "$REMOTE_HTTPS"
fi
if ! git config user.name >/dev/null 2>&1; then
  git config user.name "$OWNER"
fi
if ! git config user.email >/dev/null 2>&1; then
  git config user.email "1436783316@qq.com"
fi

info "查询远程分支状态..."
remote_sha="$(timeout 20 git ls-remote origin "refs/heads/$BRANCH" 2>/dev/null | awk '{print $1}' || true)"
if [ -n "$remote_sha" ]; then
  if git cat-file -e "${remote_sha}^{commit}" 2>/dev/null; then
    git update-ref "refs/remotes/origin/$BRANCH" "$remote_sha"
  else
    info "远程有本地缺少的新提交，正在获取（网络较慢时请耐心等待）..."
    git fetch --progress --prune origin "$BRANCH"
  fi
else
  warn "暂时无法读取 GitHub 远程状态（网络超时或握手失败），跳过同步检查；稍后推送时仍需要网络。"
fi
if git rev-parse --verify -q HEAD >/dev/null 2>&1; then
  git reset -q --hard HEAD
  git clean -fdq
fi
if git show-ref --verify --quiet "refs/heads/$BRANCH"; then
  git checkout -q "$BRANCH"
else
  git checkout -q -B "$BRANCH" "origin/$BRANCH"
fi
local_sha="$(git rev-parse "$BRANCH")"
remote_sha="$(git rev-parse "origin/$BRANCH" 2>/dev/null || true)"
if [ -n "$remote_sha" ] && [ "$local_sha" != "$remote_sha" ]; then
  if git merge-base --is-ancestor "$local_sha" "$remote_sha"; then
    info "本地分支落后于远程，已重置为 origin/$BRANCH"
    git reset -q --hard "origin/$BRANCH"
  elif git merge-base --is-ancestor "$remote_sha" "$local_sha"; then
    info "本地有尚未推送的提交，将保留并继续"
  else
    die "本地 $BRANCH 与远程 $BRANCH 已分叉。请先到 $WORK 手动处理（如 git rebase origin/$BRANCH）后重跑。"
  fi
fi
ok "本地仓库已就绪（$(git rev-parse --short HEAD)）"

step "同步 $SNAPSHOT_NAME 全部文件"
mkdir -p "$WORK/$SNAPSHOT_NAME"
info "正在用 rsync 同步（包含被 .gitignore 忽略的文件，仅排除源码的 .git 元数据）..."
rsync -a --delete --exclude='.git' --info=progress2 --human-readable "$SRC/" "$WORK/$SNAPSHOT_NAME/"
printf '\n'
if [ -e "$WORK/$SNAPSHOT_NAME/.git" ]; then
  die "检测到 $WORK/$SNAPSHOT_NAME/.git，Git 会把仓库当作嵌套仓库；请手动移除后重试"
fi
file_count="$(find "$WORK/$SNAPSHOT_NAME" -type f | wc -l | tr -d ' ')"
symlink_count="$(find "$WORK/$SNAPSHOT_NAME" -type l | wc -l | tr -d ' ')"
ok "同步完成：$file_count 个普通文件，$symlink_count 个符号链接"

step "暂存并提交变更"
info "正在强制暂存全部文件（包括被 .gitignore 忽略的文件）..."
git add -A -f -- "$SNAPSHOT_NAME"
if git diff --cached --quiet; then
  ahead="$(git rev-list --count "origin/$BRANCH..$BRANCH" 2>/dev/null || echo 0)"
  if [ "$ahead" -gt 0 ]; then
    info "文件内容没有变化，但本地有 $ahead 个尚未推送的提交，继续推送"
  else
    ok "文件内容与上次提交一致，无需新的提交或推送"
    printf '\n%s完成：已是最新状态%s\n' "$GREEN" "$RESET"
    exit 0
  fi
else
  changed="$(git diff --cached --shortstat)"
  info "本次变更: $changed"
  commit_msg="${RK3568_COMMIT_MSG:-Update $SNAPSHOT_NAME snapshot $(date '+%Y-%m-%d %H:%M:%S %z')}"
  git commit -q -m "$commit_msg"
  ok "已提交: $(git log -1 --format='%h %s')"
fi

step "推送到 GitHub"
local_sha="$(git rev-parse "$BRANCH")"
if [ "$AUTH_MODE" = "token" ]; then
  ASKPASS="$(mktemp)"
  cat > "$ASKPASS" <<'ASKPASS_EOF'
#!/bin/sh
case "$1" in
  *Username*) printf '%s\n' 'github-1436' ;;
  *Password*) printf '%s\n' "$RK3568_TOKEN_VALUE" ;;
  *) printf '\n' ;;
esac
ASKPASS_EOF
  chmod 700 "$ASKPASS"
  info "正在通过 HTTPS 推送（令牌不会写入仓库或日志）..."
  if ! env RK3568_TOKEN_VALUE="$TOKEN" GIT_ASKPASS="$ASKPASS" GIT_TERMINAL_PROMPT=0 git push --progress "$REMOTE_HTTPS" "refs/heads/$BRANCH:refs/heads/$BRANCH"; then
    printf '\n%s推送失败。%s 本地提交已保留在 %s；请检查 token 权限（该仓库 Contents: Read and write）或网络后重跑。\n' "$RED" "$RESET" "$WORK" >&2
    exit 1
  fi
else
  info "正在通过 SSH 推送..."
  if ! env GIT_SSH_COMMAND="ssh -i $SSH_KEY -o IdentitiesOnly=yes -o BatchMode=yes" git push --progress "$REMOTE_SSH" "refs/heads/$BRANCH:refs/heads/$BRANCH"; then
    printf '\n%s推送失败。%s 本地提交已保留在 %s；请检查 Deploy key 的写权限或网络后重跑。\n' "$RED" "$RESET" "$WORK" >&2
    exit 1
  fi
fi
remote_sha="$(git ls-remote origin "refs/heads/$BRANCH" 2>/dev/null | awk '{print $1}' || true)"
if [ "$remote_sha" = "$local_sha" ]; then
  git update-ref "refs/remotes/origin/$BRANCH" "$local_sha"
  ok "推送成功，远程 $BRANCH = $remote_sha"
  printf '\n%s完成%s\n' "$GREEN" "$RESET"
  printf '    提交: %s\n' "$(git log -1 --format='%h %s')"
  printf '    地址: https://github.com/%s/%s/tree/%s/%s\n' "$OWNER" "$REPO" "$BRANCH" "$SNAPSHOT_NAME"
else
  warn "推送命令已结束，但远程 $BRANCH ($remote_sha) 与本地 ($local_sha) 不一致；请稍后刷新，或重新运行脚本。"
  exit 1
fi
