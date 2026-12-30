"""Render the pinned issue from the repository's status labels, without credentials."""
import itertools
import json
import re
import sys
from urllib.parse import quote

REPO = "https://github.com/romanasa/overtone"
COLUMNS = ("Inbox", "Ready", "In progress", "Review", "Testing", "Done")


def render(issues):
    columns = {status.lower(): [] for status in COLUMNS}
    for issue in issues:
        if "pull_request" in issue or issue["number"] == 6 or issue.get("state_reason") == "not_planned":
            continue
        labels = {label["name"].lower() for label in issue["labels"]}
        stages = [name for name in columns if f"status: {name}" in labels]
        if not stages:
            continue
        # Only plain text from a title may appear in the public table.
        title = re.sub(r"^OT-\d+ · ", "", issue["title"])
        title = " ".join(re.sub(r"[^\w /«»\-]", " ", title).split())
        if len(title) > 48:
            title = title[:47].rstrip() + "…"
        stage = "done" if issue["state"] == "closed" else stages[-1]
        warning = " ⚠" if len(stages) > 1 else ""
        columns[stage].append(f'#{issue["number"]} {title}{warning}')

    columns["done"] = columns["done"][:10]
    def row(values):
        return "| " + " | ".join(values) + " |"
    lines = [
        "<!-- overtone-kanban -->",
        f"[Как работаем]({REPO}/blob/main/docs/WORKFLOW.md) · [Бэклог]({REPO}/blob/main/docs/BACKLOG.md)",
        "",
        row(f"{name} ({len(cards)})" for name, cards in zip(COLUMNS, columns.values())),
        row("---" for _ in COLUMNS),
    ]
    lines.extend(row(cards) for cards in itertools.zip_longest(*columns.values(), fillvalue=""))
    lines.extend([
        "",
        "Чтобы переместить задачу, замените её метку `status: …`. Оставьте одну такую метку. "
        "Знак ⚠ указывает на несколько этапов. После приёмки закройте задачу как выполненную.",
        "",
        "До десяти последних выполненных задач видны в Done. "
        f"[Все закрытые задачи]({REPO}/issues?q={quote('is:issue is:closed')}).",
    ])
    return "\n".join(lines)


if __name__ == "__main__":
    print(render(itertools.chain.from_iterable(json.load(sys.stdin))))
