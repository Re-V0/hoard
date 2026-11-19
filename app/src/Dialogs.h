// Copyright (c) 2026 re-v0
// SPDX-License-Identifier: MPL-2.0
//
// This Source Code Form is subject to the terms of the Mozilla Public
// License, v. 2.0. If a copy of the MPL was not distributed with this
// file, You can obtain one at https://mozilla.org/MPL/2.0/.

#pragma once

#include "Library.h"

#include <QDialog>

class QCheckBox;
class QListWidget;
class QPlainTextEdit;
class QTreeWidget;

// What the library is: B.LAIR_QT's, folders, folders left out.
class LibraryDialog : public QDialog {
    Q_OBJECT
public:
    explicit LibraryDialog(const Library::Setup &setup, QWidget *parent = nullptr);
    Library::Setup result() const;

    // For the tests: the folder pickers can be replaced.
    QListWidget *folderList() const { return m_folders; }
    QListWidget *excludedList() const { return m_excluded; }

private:
    QWidget *folderBox(const QString &title, const QString &hint, QListWidget *list);

    QCheckBox *m_blairqt;
    QListWidget *m_folders;
    QListWidget *m_excluded;
};

// Which sites suggestions come from; adding a site or a B.LAIR_QT plugin.
class SitesDialog : public QDialog {
    Q_OBJECT
public:
    explicit SitesDialog(QWidget *parent = nullptr);
    QStringList chosen() const;

private:
    void fill();
    void addSite();
    void removeSite();

    QTreeWidget *m_list;
    QStringList m_chosen;
};

// The blacklist: B.LAIR_QT's, shown as it is, and HOARD's own tags.
class BlacklistDialog : public QDialog {
    Q_OBJECT
public:
    explicit BlacklistDialog(QWidget *parent = nullptr);
    // HOARD's own tags as typed: split at spaces, commas and lines.
    QStringList ownTags() const;
    QPlainTextEdit *ownEditor() const { return m_own; }

private:
    QPlainTextEdit *m_own;
};
