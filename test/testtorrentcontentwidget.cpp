/*
 * Bittorrent Client using Qt and libtorrent.
 * Copyright (C) 2025  qBittorrent project
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 *
 * In addition, as a special exception, the copyright holders give permission to
 * link this program with the OpenSSL project's "OpenSSL" library (or with
 * modified versions of it that use the same license as the "OpenSSL" library),
 * and distribute the linked executables. You must obey the GNU General Public
 * License in all respects for all of the code used other than "OpenSSL".  If you
 * modify file(s), you may extend this exception to your version of the file(s),
 * but you are not obligated to do so. If you do not wish to do so, delete this
 * exception statement from your version.
 */

#include <QApplication>
#include <QItemSelectionModel>
#include <QModelIndex>
#include <QObject>
#include <QTest>

#include "base/bittorrent/downloadpriority.h"
#include "base/bittorrent/torrentcontenthandler.h"
#include "base/global.h"
#include "base/path.h"
#include "gui/filterpatternformat.h"
#include "gui/torrentcontentfiltermodel.h"
#include "gui/torrentcontentmodel.h"
#include "gui/torrentcontentmodelitem.h"
#include "gui/torrentcontentwidget.h"

namespace
{
    class FakeTorrentContentHandler final : public BitTorrent::TorrentContentHandler
    {
    public:
        explicit FakeTorrentContentHandler(const PathList &filePaths, const QList<qlonglong> &fileSizes)
            : m_filePaths(filePaths)
            , m_fileSizes(fileSizes)
            , m_filePriorities(filePaths.size(), BitTorrent::DownloadPriority::Normal)
        {
            Q_ASSERT(filePaths.size() == fileSizes.size());
        }

        bool hasMetadata() const override
        {
            return true;
        }

        Path actualStorageLocation() const override
        {
            return {};
        }

        Path actualFilePath([[maybe_unused]] int fileIndex) const override
        {
            return {};
        }

        int filesCount() const override
        {
            return m_filePaths.size();
        }

        Path filePath(int index) const override
        {
            Q_ASSERT((index >= 0) && (index < m_filePaths.size()));
            return m_filePaths.at(index);
        }

        qlonglong fileSize(int index) const override
        {
            Q_ASSERT((index >= 0) && (index < m_fileSizes.size()));
            return m_fileSizes.at(index);
        }

        void renameFile(int index, const Path &newFilePath) override
        {
            Q_ASSERT((index >= 0) && (index < m_filePaths.size()));
            m_filePaths[index] = newFilePath;
        }

        QList<BitTorrent::DownloadPriority> filePriorities() const override
        {
            return m_filePriorities;
        }

        QList<qreal> filesProgress() const override
        {
            return QList<qreal>(m_filePaths.size(), 0);
        }

        QFuture<QList<qreal>> fetchAvailableFileFractions() const override
        {
#if (QT_VERSION >= QT_VERSION_CHECK(6, 6, 0))
            return QtFuture::makeReadyValueFuture(QList<qreal>(m_filePaths.size(), 0));
#else
            return QtFuture::makeReadyFuture(QList<qreal>(m_filePaths.size(), 0));
#endif
        }

        void prioritizeFiles(const QList<BitTorrent::DownloadPriority> &priorities) override
        {
            Q_ASSERT(priorities.size() == m_filePaths.size());
            m_filePriorities = priorities;
            emit prioritiesChanged();
        }

        void flushCache() const override
        {
        }

        const PathList &filePaths() const
        {
            return m_filePaths;
        }

        void setFilePrioritiesDirect(const QList<BitTorrent::DownloadPriority> &priorities)
        {
            m_filePriorities = priorities;
        }

    signals:
        void prioritiesChanged();

    private:
        PathList m_filePaths;
        QList<qlonglong> m_fileSizes;
        QList<BitTorrent::DownloadPriority> m_filePriorities;
    };

    PathList createNestedFilePaths()
    {
        return {
            Path(u"my_torrent/folder_z/file_z.txt"_s),
            Path(u"my_torrent/folder_a/file_a.txt"_s),
            Path(u"my_torrent/folder_m/subfolder/file_m.txt"_s),
            Path(u"my_torrent/root_file.txt"_s)
        };
    }

    QList<qlonglong> createFileSizes(int count)
    {
        QList<qlonglong> sizes;
        sizes.reserve(count);
        for (int i = 0; i < count; ++i)
            sizes.append((i + 1) * 100);
        return sizes;
    }
}

class TestTorrentContentWidget final : public QObject
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(TestTorrentContentWidget)

public:
    TestTorrentContentWidget() = default;

private slots:
    void initTestCase();
    void cleanupTestCase();

    void testWidgetSetContentHandler();
    void testWidgetCheckAll();
    void testWidgetCheckNone();
    void testFilterPatternAffectsCheckAllScope();
    void testFilterDoesNotAffectUnderlyingPriorityOrder();
    void testSelectionModelInteraction();
    void testFolderRecursivePriorityViaWidget();
    void testMixedStateAfterPartialSelection();
    void testFilePrioritiesSyncsInOriginalOrder();

private:
    void verifyAllPrioritiesAre(FakeTorrentContentHandler *handler, BitTorrent::DownloadPriority expected);
    void verifyPrioritiesMatchOriginalOrder(FakeTorrentContentHandler *handler,
                                              const QList<BitTorrent::DownloadPriority> &expected);
};

void TestTorrentContentWidget::initTestCase()
{
}

void TestTorrentContentWidget::cleanupTestCase()
{
}

void TestTorrentContentWidget::verifyAllPrioritiesAre(FakeTorrentContentHandler *handler,
                                                        BitTorrent::DownloadPriority expected)
{
    const QList<BitTorrent::DownloadPriority> priorities = handler->filePriorities();
    for (const auto &prio : priorities)
    {
        QCOMPARE(prio, expected);
    }
}

void TestTorrentContentWidget::verifyPrioritiesMatchOriginalOrder(FakeTorrentContentHandler *handler,
                                                                     const QList<BitTorrent::DownloadPriority> &expected)
{
    const QList<BitTorrent::DownloadPriority> actual = handler->filePriorities();
    QCOMPARE(actual.size(), expected.size());
    for (qsizetype i = 0; i < expected.size(); ++i)
    {
        QCOMPARE(actual[i], expected[i]);
    }
}

void TestTorrentContentWidget::testWidgetSetContentHandler()
{
    const PathList filePaths = createNestedFilePaths();
    const QList<qlonglong> fileSizes = createFileSizes(filePaths.size());

    auto *handler = new FakeTorrentContentHandler(filePaths, fileSizes);
    TorrentContentWidget widget;

    QCOMPARE(widget.contentHandler(), nullptr);

    widget.setContentHandler(handler);

    QCOMPARE(widget.contentHandler(), handler);

    const QList<BitTorrent::DownloadPriority> priorities = handler->filePriorities();
    QCOMPARE(priorities.size(), filePaths.size());
    for (const auto &prio : priorities)
    {
        QCOMPARE(prio, BitTorrent::DownloadPriority::Normal);
    }
}

void TestTorrentContentWidget::testWidgetCheckAll()
{
    const PathList filePaths = {
        Path(u"file1.txt"_s),
        Path(u"file2.txt"_s),
        Path(u"folder/file3.txt"_s)
    };
    const QList<qlonglong> fileSizes = createFileSizes(filePaths.size());

    auto *handler = new FakeTorrentContentHandler(filePaths, fileSizes);
    handler->setFilePrioritiesDirect(QList<BitTorrent::DownloadPriority>(
        filePaths.size(), BitTorrent::DownloadPriority::Ignored));

    TorrentContentWidget widget;
    widget.setContentHandler(handler);

    verifyAllPrioritiesAre(handler, BitTorrent::DownloadPriority::Ignored);

    widget.checkAll();

    const QList<BitTorrent::DownloadPriority> priorities = handler->filePriorities();
    for (const auto &prio : priorities)
    {
        QVERIFY(prio != BitTorrent::DownloadPriority::Ignored);
    }
}

void TestTorrentContentWidget::testWidgetCheckNone()
{
    const PathList filePaths = {
        Path(u"file1.txt"_s),
        Path(u"file2.txt"_s),
        Path(u"folder/file3.txt"_s)
    };
    const QList<qlonglong> fileSizes = createFileSizes(filePaths.size());

    auto *handler = new FakeTorrentContentHandler(filePaths, fileSizes);

    TorrentContentWidget widget;
    widget.setContentHandler(handler);

    verifyAllPrioritiesAre(handler, BitTorrent::DownloadPriority::Normal);

    widget.checkNone();

    verifyAllPrioritiesAre(handler, BitTorrent::DownloadPriority::Ignored);
}

void TestTorrentContentWidget::testFilterPatternAffectsCheckAllScope()
{
    const PathList filePaths = {
        Path(u"apple.txt"_s),
        Path(u"banana.txt"_s),
        Path(u"cherry.txt"_s),
        Path(u"date.txt"_s)
    };
    const QList<qlonglong> fileSizes = createFileSizes(filePaths.size());

    auto *handler = new FakeTorrentContentHandler(filePaths, fileSizes);

    TorrentContentWidget widget;
    widget.setContentHandler(handler);

    verifyAllPrioritiesAre(handler, BitTorrent::DownloadPriority::Normal);

    widget.setFilterPattern(QStringLiteral("apple"), FilterPatternFormat::PlainText);

    widget.checkNone();

    const QList<BitTorrent::DownloadPriority> priorities = handler->filePriorities();

    QCOMPARE(priorities[0], BitTorrent::DownloadPriority::Ignored);

    QCOMPARE(priorities[1], BitTorrent::DownloadPriority::Normal);
    QCOMPARE(priorities[2], BitTorrent::DownloadPriority::Normal);
    QCOMPARE(priorities[3], BitTorrent::DownloadPriority::Normal);

    widget.setFilterPattern(QString(), FilterPatternFormat::PlainText);

    widget.checkAll();

    const QList<BitTorrent::DownloadPriority> finalPriorities = handler->filePriorities();
    for (const auto &prio : finalPriorities)
    {
        QVERIFY(prio != BitTorrent::DownloadPriority::Ignored);
    }
}

void TestTorrentContentWidget::testFilterDoesNotAffectUnderlyingPriorityOrder()
{
    const PathList originalOrderPaths = {
        Path(u"zebra.txt"_s),
        Path(u"alpha.txt"_s),
        Path(u"mango.txt"_s),
        Path(u"delta.txt"_s)
    };
    const QList<qlonglong> fileSizes = createFileSizes(originalOrderPaths.size());

    auto *handler = new FakeTorrentContentHandler(originalOrderPaths, fileSizes);

    const QList<BitTorrent::DownloadPriority> expectedPriorities = {
        BitTorrent::DownloadPriority::Maximum,
        BitTorrent::DownloadPriority::High,
        BitTorrent::DownloadPriority::Normal,
        BitTorrent::DownloadPriority::Ignored
    };
    handler->setFilePrioritiesDirect(expectedPriorities);

    TorrentContentWidget widget;
    widget.setContentHandler(handler);

    verifyPrioritiesMatchOriginalOrder(handler, expectedPriorities);

    widget.setFilterPattern(QStringLiteral("a"), FilterPatternFormat::PlainText);

    verifyPrioritiesMatchOriginalOrder(handler, expectedPriorities);

    widget.setFilterPattern(QString(), FilterPatternFormat::PlainText);

    verifyPrioritiesMatchOriginalOrder(handler, expectedPriorities);

    for (qsizetype i = 0; i < originalOrderPaths.size(); ++i)
    {
        QCOMPARE(handler->filePath(static_cast<int>(i)), originalOrderPaths[i]);
    }
}

void TestTorrentContentWidget::testSelectionModelInteraction()
{
    const PathList filePaths = {
        Path(u"file1.txt"_s),
        Path(u"file2.txt"_s),
        Path(u"file3.txt"_s)
    };
    const QList<qlonglong> fileSizes = createFileSizes(filePaths.size());

    auto *handler = new FakeTorrentContentHandler(filePaths, fileSizes);

    TorrentContentWidget widget;
    widget.setContentHandler(handler);

    QItemSelectionModel *selectionModel = widget.selectionModel();
    QVERIFY(selectionModel != nullptr);

    const QModelIndex firstIndex = widget.model()->index(0, 0);
    if (firstIndex.isValid())
    {
        selectionModel->select(firstIndex, QItemSelectionModel::Select | QItemSelectionModel::Rows);

        const QModelIndexList selectedRows = selectionModel->selectedRows();
        QVERIFY(!selectedRows.isEmpty());
    }

    verifyAllPrioritiesAre(handler, BitTorrent::DownloadPriority::Normal);
}

void TestTorrentContentWidget::testFolderRecursivePriorityViaWidget()
{
    const PathList filePaths = {
        Path(u"parent/child1.txt"_s),
        Path(u"parent/child2.txt"_s),
        Path(u"parent/subfolder/grandchild.txt"_s),
        Path(u"sibling.txt"_s)
    };
    const QList<qlonglong> fileSizes = createFileSizes(filePaths.size());

    auto *handler = new FakeTorrentContentHandler(filePaths, fileSizes);

    TorrentContentWidget widget;
    widget.setContentHandler(handler);

    verifyAllPrioritiesAre(handler, BitTorrent::DownloadPriority::Normal);

    widget.setFilterPattern(QStringLiteral("parent"), FilterPatternFormat::PlainText);

    widget.checkNone();

    widget.setFilterPattern(QString(), FilterPatternFormat::PlainText);

    const QList<BitTorrent::DownloadPriority> priorities = handler->filePriorities();
    QCOMPARE(priorities.size(), 4);

    QCOMPARE(priorities[3], BitTorrent::DownloadPriority::Normal);
}

void TestTorrentContentWidget::testMixedStateAfterPartialSelection()
{
    const PathList filePaths = {
        Path(u"folder/file1.txt"_s),
        Path(u"folder/file2.txt"_s),
        Path(u"folder/file3.txt"_s)
    };
    const QList<qlonglong> fileSizes = createFileSizes(filePaths.size());

    auto *handler = new FakeTorrentContentHandler(filePaths, fileSizes);

    TorrentContentWidget widget;
    widget.setContentHandler(handler);

    verifyAllPrioritiesAre(handler, BitTorrent::DownloadPriority::Normal);

    const QList<BitTorrent::DownloadPriority> mixedPriorities = {
        BitTorrent::DownloadPriority::Normal,
        BitTorrent::DownloadPriority::Ignored,
        BitTorrent::DownloadPriority::Normal
    };
    handler->setFilePrioritiesDirect(mixedPriorities);

    widget.refresh();

    verifyPrioritiesMatchOriginalOrder(handler, mixedPriorities);
}

void TestTorrentContentWidget::testFilePrioritiesSyncsInOriginalOrder()
{
    const PathList originalOrderPaths = {
        Path(u"file_0.txt"_s),
        Path(u"file_1.txt"_s),
        Path(u"file_2.txt"_s),
        Path(u"file_3.txt"_s)
    };
    const QList<qlonglong> fileSizes = createFileSizes(originalOrderPaths.size());

    auto *handler = new FakeTorrentContentHandler(originalOrderPaths, fileSizes);

    const QList<BitTorrent::DownloadPriority> initialPriorities = {
        BitTorrent::DownloadPriority::Maximum,
        BitTorrent::DownloadPriority::High,
        BitTorrent::DownloadPriority::Normal,
        BitTorrent::DownloadPriority::Ignored
    };
    handler->setFilePrioritiesDirect(initialPriorities);

    TorrentContentWidget widget;
    widget.setContentHandler(handler);

    verifyPrioritiesMatchOriginalOrder(handler, initialPriorities);

    widget.checkAll();

    const QList<BitTorrent::DownloadPriority> afterCheckAll = handler->filePriorities();
    for (const auto &prio : afterCheckAll)
    {
        QVERIFY(prio != BitTorrent::DownloadPriority::Ignored);
    }

    widget.checkNone();

    verifyAllPrioritiesAre(handler, BitTorrent::DownloadPriority::Ignored);

    for (qsizetype i = 0; i < originalOrderPaths.size(); ++i)
    {
        QCOMPARE(handler->filePath(static_cast<int>(i)), originalOrderPaths[i]);
    }
}

QTEST_MAIN(TestTorrentContentWidget)
#include "testtorrentcontentwidget.moc"
