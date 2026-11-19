// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#include "Dialogs.h"
#include "Ranker.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QPushButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace {

QStringList items(const QListWidget *list)
{
    QStringList values;
    for (int i = 0; i < list->count(); ++i)
        values << list->item(i)->data(Qt::UserRole).toString();
    return values;
}

void addItem(QListWidget *list, const QString &folder)
{
    if (folder.isEmpty() || items(list).contains(QDir::cleanPath(folder)))
        return;
    auto *item = new QListWidgetItem(QDir::toNativeSeparators(folder), list);
    item->setData(Qt::UserRole, QDir::cleanPath(folder));
    item->setToolTip(item->text());
}

} // namespace

LibraryDialog::LibraryDialog(const Library::Setup &setup, QWidget *parent)
    : QDialog(parent),
      m_blairqt(new QCheckBox(tr("B.LAIR_QT's library"), this)),
      m_folders(new QListWidget(this)),
      m_excluded(new QListWidget(this))
{
    setWindowTitle(tr("Library"));
    resize(560, 520);
    auto *layout = new QVBoxLayout(this);

    auto *intro = new QLabel(tr("HOARD learns your taste from these pictures. Files are only read; "
                                "a picture left out is forgotten by HOARD, never deleted."), this);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    const bool hasBlairqt = QFileInfo(Library::blairqtDatabase()).isFile();
    m_blairqt->setChecked(setup.useBlairqt && hasBlairqt);
    m_blairqt->setEnabled(hasBlairqt);
    m_blairqt->setToolTip(hasBlairqt ? QDir::toNativeSeparators(Library::blairqtDatabase())
                                     : tr("B.LAIR_QT's library is not there"));
    layout->addWidget(m_blairqt);

    for (const QString &folder : setup.folders)
        addItem(m_folders, folder);
    for (const QString &folder : setup.excluded)
        addItem(m_excluded, folder);
    layout->addWidget(folderBox(tr("Folders"), tr("Pictures in these folders and their subfolders."), m_folders), 1);
    layout->addWidget(folderBox(tr("Left out"),
                                tr("Folders skipped everywhere, B.LAIR_QT's library included - "
                                   "for example one another program downloads into."),
                                m_excluded), 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

QWidget *LibraryDialog::folderBox(const QString &title, const QString &hint, QListWidget *list)
{
    auto *box = new QGroupBox(title, this);
    auto *layout = new QVBoxLayout(box);
    auto *label = new QLabel(hint, box);
    label->setWordWrap(true);
    layout->addWidget(label);
    auto *row = new QHBoxLayout;
    row->addWidget(list, 1);
    auto *side = new QVBoxLayout;
    auto *add = new QPushButton(tr("Add…"), box);
    auto *remove = new QPushButton(tr("Remove"), box);
    side->addWidget(add);
    side->addWidget(remove);
    side->addStretch(1);
    row->addLayout(side);
    layout->addLayout(row);
    connect(add, &QPushButton::clicked, this, [this, list, title]() {
        addItem(list, QFileDialog::getExistingDirectory(this, title, QDir::homePath()));
    });
    connect(remove, &QPushButton::clicked, list, [list]() { qDeleteAll(list->selectedItems()); });
    list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    return box;
}

Library::Setup LibraryDialog::result() const
{
    Library::Setup setup;
    setup.useBlairqt = m_blairqt->isChecked() || !m_blairqt->isEnabled();
    setup.folders = items(m_folders);
    setup.excluded = items(m_excluded);
    return setup;
}

// --- sites -------------------------------------------------------------------

SitesDialog::SitesDialog(QWidget *parent)
    : QDialog(parent),
      m_list(new QTreeWidget(this)),
      m_chosen(Library::suggestFrom())
{
    setWindowTitle(tr("Sites"));
    resize(640, 520);
    auto *layout = new QVBoxLayout(this);
    auto *intro = new QLabel(tr("Suggestions come from the ticked sites. The list is B.LAIR_QT's: its sites "
                                "and plugins work here too; sites added here are HOARD's own."), this);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    m_list->setHeaderLabels({tr("Site"), tr("Engine"), tr("From")});
    m_list->setRootIsDecorated(false);
    m_list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    layout->addWidget(m_list, 1);
    fill();

    auto *row = new QHBoxLayout;
    auto *add = new QPushButton(tr("Add a site…"), this);
    auto *remove = new QPushButton(tr("Remove"), this);
    row->addWidget(add);
    row->addWidget(remove);
    row->addStretch(1);
    layout->addLayout(row);
    connect(add, &QPushButton::clicked, this, &SitesDialog::addSite);
    connect(remove, &QPushButton::clicked, this, &SitesDialog::removeSite);
    connect(m_list, &QTreeWidget::currentItemChanged, this, [remove](QTreeWidgetItem *item) {
        remove->setEnabled(item && item->data(0, Qt::UserRole + 1).toString() == QLatin1String("HOARD"));
    });
    remove->setEnabled(false);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

void SitesDialog::fill()
{
    if (m_list->topLevelItemCount() > 0)
        m_chosen = chosen();
    m_list->clear();
    for (const Library::Site &site : Library::sites()) {
        auto *item = new QTreeWidgetItem(m_list, {site.name, site.flavor, site.origin});
        item->setData(0, Qt::UserRole, site.name);
        item->setData(0, Qt::UserRole + 1, site.origin);
        item->setToolTip(0, site.baseUrl);
        if (site.supported()) {
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
            item->setCheckState(0, m_chosen.contains(site.name) ? Qt::Checked : Qt::Unchecked);
        } else {
            item->setFlags(item->flags() & ~Qt::ItemIsEnabled);
            item->setToolTip(0, tr("HOARD cannot search %1 sites yet").arg(site.flavor));
        }
    }
}

QStringList SitesDialog::chosen() const
{
    QStringList names;
    for (int i = 0; i < m_list->topLevelItemCount(); ++i) {
        const QTreeWidgetItem *item = m_list->topLevelItem(i);
        if (item->checkState(0) == Qt::Checked)
            names << item->data(0, Qt::UserRole).toString();
    }
    return names;
}

void SitesDialog::addSite()
{
    QDialog form(this);
    form.setWindowTitle(tr("Add a site"));
    auto *layout = new QFormLayout(&form);
    auto *name = new QLineEdit(&form);
    auto *engine = new QComboBox(&form);
    for (const QString &flavor : Library::flavors())
        engine->addItem(flavor == QLatin1String("python") ? tr("Python plugin (as in B.LAIR_QT)") : flavor, flavor);
    auto *address = new QLineEdit(&form);
    address->setPlaceholderText(QStringLiteral("https://"));
    auto *script = new QLineEdit(&form);
    auto *browse = new QPushButton(tr("Choose…"), &form);
    auto *scriptRow = new QHBoxLayout;
    scriptRow->addWidget(script, 1);
    scriptRow->addWidget(browse);
    auto *login = new QLineEdit(&form);
    login->setPlaceholderText(tr("optional"));
    auto *key = new QLineEdit(&form);
    key->setPlaceholderText(tr("optional"));
    key->setEchoMode(QLineEdit::PasswordEchoOnEdit);
    layout->addRow(tr("Name"), name);
    layout->addRow(tr("Engine"), engine);
    layout->addRow(tr("Address"), address);
    layout->addRow(tr("Plugin"), scriptRow);
    layout->addRow(tr("Login or user ID"), login);
    layout->addRow(tr("API key"), key);
    auto *keyNote = new QLabel(tr("For sites that want an account, such as gelbooru.com or e621. Kept like B.LAIR_QT "
                                  "keeps it: in %1, readable by you.").arg(QDir::toNativeSeparators(Library::customSitesPath())),
                               &form);
    keyNote->setWordWrap(true);
    layout->addRow(keyNote);
    auto updatePlugin = [engine, script, browse]() {
        const bool python = engine->currentData().toString() == QLatin1String("python");
        script->setEnabled(python);
        browse->setEnabled(python);
    };
    updatePlugin();
    connect(engine, &QComboBox::currentIndexChanged, &form, updatePlugin);
    connect(browse, &QPushButton::clicked, &form, [&form, script]() {
        const QString file = QFileDialog::getOpenFileName(&form, tr("Plugin"), QDir::homePath(), tr("Python (*.py)"));
        if (!file.isEmpty())
            script->setText(file);
    });
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &form);
    layout->addRow(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &form, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &form, [&]() {
        const QUrl url(address->text().trimmed());
        const bool python = engine->currentData().toString() == QLatin1String("python");
        if (name->text().trimmed().isEmpty() || !url.isValid() || !url.scheme().startsWith(QLatin1String("http"))
            || (python && !QFileInfo(script->text()).isFile())) {
            QMessageBox::warning(&form, tr("Add a site"),
                                 tr("A site needs a name, an http(s) address and, for a plugin, its .py file."));
            return;
        }
        form.accept();
    });
    if (form.exec() != QDialog::Accepted)
        return;
    Library::Site site{name->text().trimmed(), engine->currentData().toString(),
                       address->text().trimmed().chopped(address->text().trimmed().endsWith(QLatin1Char('/')) ? 1 : 0),
                       script->isEnabled() ? script->text() : QString(), QStringLiteral("HOARD"),
                       login->text().trimmed(), key->text().trimmed()};
    if (!Library::addSite(site)) {
        QMessageBox::warning(this, tr("Add a site"), tr("Could not write %1").arg(Library::customSitesPath()));
        return;
    }
    m_chosen = chosen();
    m_chosen << site.name;
    m_list->clear();
    fill();
}

void SitesDialog::removeSite()
{
    QTreeWidgetItem *item = m_list->currentItem();
    if (!item || item->data(0, Qt::UserRole + 1).toString() != QLatin1String("HOARD"))
        return;
    Library::removeSite(item->data(0, Qt::UserRole).toString());
    fill();
}

// --- blacklist ---------------------------------------------------------------

BlacklistDialog::BlacklistDialog(QWidget *parent)
    : QDialog(parent),
      m_own(new QPlainTextEdit(this))
{
    setWindowTitle(tr("Blacklist"));
    resize(560, 560);
    auto *layout = new QVBoxLayout(this);
    auto *intro = new QLabel(tr("Pictures with any of these tags are not suggested and not shown. "
                                "The tags apply to every site, both when HOARD looks for pictures and on the board."),
                             this);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto *ownBox = new QGroupBox(tr("HOARD's own"), this);
    auto *ownLayout = new QVBoxLayout(ownBox);
    m_own->setPlaceholderText(tr("tags, separated by spaces or new lines"));
    m_own->setPlainText(Library::ownBlacklist().join(QLatin1Char('\n')));
    ownLayout->addWidget(m_own);
    layout->addWidget(ownBox, 1);

    auto *blairqtBox = new QGroupBox(tr("From B.LAIR_QT"), this);
    auto *blairqtLayout = new QVBoxLayout(blairqtBox);
    const Ranker::Blacklist blairqt = Ranker::loadBlacklist();
    auto *list = new QTreeWidget(blairqtBox);
    list->setHeaderLabels({tr("Where"), tr("Tags")});
    list->setRootIsDecorated(false);
    list->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    auto sorted = [](const QSet<QString> &tags) {
        QStringList values(tags.cbegin(), tags.cend());
        values.sort();
        return values.join(QStringLiteral(", "));
    };
    if (!blairqt.global.isEmpty())
        new QTreeWidgetItem(list, {tr("Every site"), sorted(blairqt.global)});
    QStringList sites = blairqt.perSource.keys();
    sites.sort();
    for (const QString &site : sites)
        new QTreeWidgetItem(list, {site, sorted(blairqt.perSource.value(site))});
    if (list->topLevelItemCount() == 0)
        new QTreeWidgetItem(list, {tr("—"), tr("B.LAIR_QT has no blacklist")});
    blairqtLayout->addWidget(list);
    auto *note = new QLabel(tr("These are read from B.LAIR_QT's settings; change them there (Settings → Search → Tag blacklist)."),
                            blairqtBox);
    note->setWordWrap(true);
    blairqtLayout->addWidget(note);
    layout->addWidget(blairqtBox, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

QStringList BlacklistDialog::ownTags() const
{
    static const QRegularExpression separators(QStringLiteral("[\\s,]+"));
    return m_own->toPlainText().split(separators, Qt::SkipEmptyParts);
}
