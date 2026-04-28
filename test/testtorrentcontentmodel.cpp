/*
 * Bittorrent Client using Qt and libtorrent.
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
 */

#include <QApplication>
#include <QItemSelectionModel>
#include <QList>
#include <QObject>
#include <QRegularExpression>
#include <QTest>
#include <QTemporaryDir>
#include <QVector>

#include "base/bittorrent/downloadpriority.h"
#include "base/bittorrent/torrentcontenthandler.h"
#include "base/path.h"
#include "base/preferences.h"
#include "base/profile.h"
#include "base/settingsstorage.h"
#include "gui/filterpatternformat.h"
#include "gui/torrentcontentfiltermodel.h"
#include "gui/torrentcontentmodel.h"
#include "gui/torrentcontentmodelitem.h"
#include "gui/torrentcontentwidget.h"
#include "gui/uithememanager.h"

namespace
{
    struct TestFile
    {
        QString path;
        qlonglong size;
        BitTorrent::DownloadPriority priority;
    };

    class FakeTorrentContentHandler final : public BitTorrent::TorrentContentHandler
    {
    public:
        explicit FakeTorrentContentHandler(const QVector<TestFile> &files)
            : m_hasMetadata(true)
        {
            for (const TestFile &file : files)
            {
                m_filePaths.append(Path(file.path));
                m_fileSizes.append(file.size);
                m_filePriorities.append(file.priority);
            }
        }

        bool hasMetadata() const override
        {
            return m_hasMetadata;
        }

        Path actualStorageLocation() const override
        {
            return {};
        }

        Path actualFilePath(int fileIndex) const override
        {
            return m_filePaths.value(fileIndex);
        }

        int filesCount() const override
        {
            return m_filePaths.size();
        }

        Path filePath(int index) const override
        {
            return m_filePaths.value(index);
        }

        qlonglong fileSize(int index) const override
        {
            return m_fileSizes.value(index);
        }

        void renameFile(int index, const Path &newPath) override
        {
            if ((index >= 0) && (index < m_filePaths.size()))
                m_filePaths[index] = newPath;
        }

        QList<BitTorrent::DownloadPriority> filePriorities() const override
        {
            return m_filePriorities;
        }

        QList<qreal> filesProgress() const override
        {
            return QList<qreal>(filesCount(), 0);
        }

        QFuture<QList<qreal>> fetchAvailableFileFractions() const override
        {
#if (QT_VERSION >= QT_VERSION_CHECK(6, 6, 0))
            return QtFuture::makeReadyValueFuture(QList<qreal>(filesCount(), 0));
#else
            return QtFuture::makeReadyFuture(QList<qreal>(filesCount(), 0));
#endif
        }

        void prioritizeFiles(const QList<BitTorrent::DownloadPriority> &priorities) override
        {
            Q_ASSERT(priorities.size() == filesCount());
            m_filePriorities = priorities;
            if (m_onPrioritiesChanged)
                m_onPrioritiesChanged();
        }

        void flushCache() const override
        {
        }

        void setPrioritiesChangedCallback(const std::function<void ()> &callback)
        {
            m_onPrioritiesChanged = callback;
        }

        void setHasMetadata(bool hasMetadata)
        {
            m_hasMetadata = hasMetadata;
        }

    private:
        bool m_hasMetadata = true;
        PathList m_filePaths;
        QList<qlonglong> m_fileSizes;
        QList<BitTorrent::DownloadPriority> m_filePriorities;
        std::function<void ()> m_onPrioritiesChanged;
    };
}

class TestTorrentContentModelFull final : public QObject
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(TestTorrentContentModelFull)

public:
    TestTorrentContentModelFull() = default;

private slots:
    void initTestCase();
    void cleanupTestCase();

    void testModelConstruction();
    void testFileTreeBuild();
    void testFilterModel();
    void testFilterPatternPlainText();
    void testFilterPatternWildcards();
    void testFilterPatternRegex();
    void testFolderPriorityRecursion();
    void testMixedState();
    void testNestedFolderPropagation();
    void testCheckAll();
    void testCheckNone();
    void testWidgetCheckAll();
    void testWidgetCheckNone();
    void testWidgetSelectionModel();
    void testWidgetFilterPattern();
    void testPrioritySyncOrder();
    void testWidgetPrioritySync();

private:
    QTemporaryDir *m_tempDir = nullptr;
};

void TestTorrentContentModelFull::initTestCase()
{
    m_tempDir = new QTemporaryDir;
    QVERIFY(m_tempDir->isValid());

    Profile::initInstance(Path(m_tempDir->path()), QString(), false);
    SettingsStorage::initInstance();
    Preferences::initInstance();
    UIThemeManager::initInstance();
}

void TestTorrentContentModelFull::cleanupTestCase()
{
    UIThemeManager::freeInstance();
    Preferences::freeInstance();
    SettingsStorage::freeInstance();
    Profile::freeInstance();

    delete m_tempDir;
}

void TestTorrentContentModelFull::testModelConstruction()
{
    TorrentContentModel model;
    QVERIFY(model.contentHandler() == nullptr);
    QCOMPARE(model.rowCount(), 0);
}

void TestTorrentContentModelFull::testFileTreeBuild()
{
    const QVector<TestFile> testFiles = {
        {u"folder1/file1.txt"_s, 1000, BitTorrent::DownloadPriority::Normal},
        {u"folder1/file2.txt"_s, 2000, BitTorrent::DownloadPriority::Normal},
        {u"folder2/subfolder/file3.txt"_s, 3000, BitTorrent::DownloadPriority::Normal},
        {u"rootfile.txt"_s, 4000, BitTorrent::DownloadPriority::Normal}
    };
    auto handler = std::make_unique<FakeTorrentContentHandler>(testFiles);

    TorrentContentModel model;
    model.setContentHandler(handler.get());

    QCOMPARE(model.rowCount(), 3);

    const QModelIndex rootFileIndex = model.index(0, 0);
    QVERIFY(rootFileIndex.isValid());
    QCOMPARE(model.data(rootFileIndex).toString(), u"rootfile.txt"_s);
    QCOMPARE(model.itemType(rootFileIndex), TorrentContentModelItem::FileType);

    const QModelIndex folder1Index = model.index(1, 0);
    QVERIFY(folder1Index.isValid());
    QCOMPARE(model.data(folder1Index).toString(), u"folder1"_s);
    QCOMPARE(model.itemType(folder1Index), TorrentContentModelItem::FolderType);
    QCOMPARE(model.rowCount(folder1Index), 2);

    const QModelIndex folder2Index = model.index(2, 0);
    QVERIFY(folder2Index.isValid());
    QCOMPARE(model.data(folder2Index).toString(), u"folder2"_s);
    QCOMPARE(model.itemType(folder2Index), TorrentContentModelItem::FolderType);
    QCOMPARE(model.rowCount(folder2Index), 1);

    const QModelIndex subfolderIndex = model.index(0, 0, folder2Index);
    QVERIFY(subfolderIndex.isValid());
    QCOMPARE(model.data(subfolderIndex).toString(), u"subfolder"_s);
    QCOMPARE(model.itemType(subfolderIndex), TorrentContentModelItem::FolderType);
    QCOMPARE(model.rowCount(subfolderIndex), 1);

    model.setContentHandler(nullptr);
}

void TestTorrentContentModelFull::testFilterModel()
{
    const QVector<TestFile> testFiles = {
        {u"folder1/file1.txt"_s, 1000, BitTorrent::DownloadPriority::Normal},
        {u"folder1/file2.txt"_s, 2000, BitTorrent::DownloadPriority::Normal},
        {u"folder2/subfolder/file3.txt"_s, 3000, BitTorrent::DownloadPriority::Normal},
        {u"rootfile.txt"_s, 4000, BitTorrent::DownloadPriority::Normal}
    };
    auto handler = std::make_unique<FakeTorrentContentHandler>(testFiles);

    TorrentContentModel model;
    TorrentContentFilterModel filterModel;
    filterModel.setSourceModel(&model);

    model.setContentHandler(handler.get());

    QCOMPARE(filterModel.rowCount(), 3);

    filterModel.setFilterFixedString(u"file1"_s);
    filterModel.setFilterCaseSensitivity(Qt::CaseInsensitive);

    QCOMPARE(filterModel.rowCount(), 1);

    const QModelIndex folder1Index = filterModel.index(0, 0);
    QVERIFY(folder1Index.isValid());
    QCOMPARE(filterModel.data(folder1Index).toString(), u"folder1"_s);

    filterModel.setFilterFixedString(QString());
    QCOMPARE(filterModel.rowCount(), 3);

    model.setContentHandler(nullptr);
}

void TestTorrentContentModelFull::testFilterPatternPlainText()
{
    const QVector<TestFile> testFiles = {
        {u"docs/report.pdf"_s, 1000, BitTorrent::DownloadPriority::Normal},
        {u"docs/manual.txt"_s, 2000, BitTorrent::DownloadPriority::Normal},
        {u"videos/movie.mp4"_s, 3000, BitTorrent::DownloadPriority::Normal},
        {u"readme.txt"_s, 500, BitTorrent::DownloadPriority::Normal}
    };
    auto handler = std::make_unique<FakeTorrentContentHandler>(testFiles);

    TorrentContentModel model;
    TorrentContentFilterModel filterModel;
    filterModel.setSourceModel(&model);

    model.setContentHandler(handler.get());
    QCOMPARE(filterModel.rowCount(), 3);

    filterModel.setFilterFixedString(u".txt"_s);
    filterModel.setFilterCaseSensitivity(Qt::CaseInsensitive);

    QVERIFY(filterModel.rowCount() >= 1);

    QStringList visibleItems;
    for (int i = 0; i < filterModel.rowCount(); ++i)
    {
        const QModelIndex index = filterModel.index(i, 0);
        visibleItems.append(filterModel.data(index).toString());
    }

    QVERIFY(visibleItems.contains(u"docs"_s) || visibleItems.contains(u"readme.txt"_s));

    filterModel.setFilterFixedString(QString());
    QCOMPARE(filterModel.rowCount(), 3);

    model.setContentHandler(nullptr);
}

void TestTorrentContentModelFull::testFilterPatternWildcards()
{
    const QVector<TestFile> testFiles = {
        {u"file_001.txt"_s, 1000, BitTorrent::DownloadPriority::Normal},
        {u"file_002.txt"_s, 2000, BitTorrent::DownloadPriority::Normal},
        {u"image_001.png"_s, 3000, BitTorrent::DownloadPriority::Normal},
        {u"image_002.jpg"_s, 4000, BitTorrent::DownloadPriority::Normal}
    };
    auto handler = std::make_unique<FakeTorrentContentHandler>(testFiles);

    TorrentContentModel model;
    TorrentContentFilterModel filterModel;
    filterModel.setSourceModel(&model);

    model.setContentHandler(handler.get());
    QCOMPARE(filterModel.rowCount(), 4);

    const QString pattern = QStringLiteral("file_*.txt");
    const QString regexPattern = QRegularExpression::wildcardToRegularExpression(pattern);
    filterModel.setFilterRegularExpression(QRegularExpression(regexPattern, QRegularExpression::CaseInsensitiveOption));

    QVERIFY(filterModel.rowCount() <= 2);

    for (int i = 0; i < filterModel.rowCount(); ++i)
    {
        const QModelIndex index = filterModel.index(i, 0);
        const QString name = filterModel.data(index).toString();
        QVERIFY(name.startsWith(u"file_"_s));
        QVERIFY(name.endsWith(u".txt"_s));
    }

    filterModel.setFilterFixedString(QString());
    QCOMPARE(filterModel.rowCount(), 4);

    model.setContentHandler(nullptr);
}

void TestTorrentContentModelFull::testFilterPatternRegex()
{
    const QVector<TestFile> testFiles = {
        {u"test123.txt"_s, 1000, BitTorrent::DownloadPriority::Normal},
        {u"test456.txt"_s, 2000, BitTorrent::DownloadPriority::Normal},
        {u"other.txt"_s, 3000, BitTorrent::DownloadPriority::Normal},
        {u"data.log"_s, 4000, BitTorrent::DownloadPriority::Normal}
    };
    auto handler = std::make_unique<FakeTorrentContentHandler>(testFiles);

    TorrentContentModel model;
    TorrentContentFilterModel filterModel;
    filterModel.setSourceModel(&model);

    model.setContentHandler(handler.get());
    QCOMPARE(filterModel.rowCount(), 4);

    filterModel.setFilterRegularExpression(QRegularExpression(u"^test.*\\.txt$"_s, QRegularExpression::CaseInsensitiveOption));

    QVERIFY(filterModel.rowCount() <= 2);

    for (int i = 0; i < filterModel.rowCount(); ++i)
    {
        const QModelIndex index = filterModel.index(i, 0);
        const QString name = filterModel.data(index).toString();
        QVERIFY(name.startsWith(u"test"_s));
        QVERIFY(name.endsWith(u".txt"_s));
    }

    filterModel.setFilterFixedString(QString());
    QCOMPARE(filterModel.rowCount(), 4);

    model.setContentHandler(nullptr);
}

void TestTorrentContentModelFull::testFolderPriorityRecursion()
{
    const QVector<TestFile> testFiles = {
        {u"folder1/file1.txt"_s, 1000, BitTorrent::DownloadPriority::Ignored},
        {u"folder1/file2.txt"_s, 2000, BitTorrent::DownloadPriority::Ignored},
        {u"folder1/subfolder/file3.txt"_s, 3000, BitTorrent::DownloadPriority::Ignored}
    };
    auto handler = std::make_unique<FakeTorrentContentHandler>(testFiles);

    TorrentContentModel model;
    model.setContentHandler(handler.get());

    const QModelIndex folder1Index = model.index(0, 0);
    QVERIFY(folder1Index.isValid());
    QCOMPARE(model.data(folder1Index, Qt::CheckStateRole).toInt(), static_cast<int>(Qt::Unchecked));

    model.setData(folder1Index, Qt::Checked, Qt::CheckStateRole);

    for (int i = 0; i < model.rowCount(folder1Index); ++i)
    {
        const QModelIndex childIndex = model.index(i, 0, folder1Index);
        QVERIFY(childIndex.isValid());

        const QVariant checkState = model.data(childIndex, Qt::CheckStateRole);

        if (model.itemType(childIndex) == TorrentContentModelItem::FileType)
        {
            QCOMPARE(checkState.toInt(), static_cast<int>(Qt::Checked));
        }
        else
        {
            const QVariant childCheckState = model.data(childIndex, Qt::CheckStateRole);
            QVERIFY((childCheckState.toInt() == static_cast<int>(Qt::Checked))
                    || (childCheckState.toInt() == static_cast<int>(Qt::PartiallyChecked)));
        }
    }

    model.setData(folder1Index, Qt::Unchecked, Qt::CheckStateRole);

    for (int i = 0; i < model.rowCount(folder1Index); ++i)
    {
        const QModelIndex childIndex = model.index(i, 0, folder1Index);
        QVERIFY(childIndex.isValid());
        QCOMPARE(model.data(childIndex, Qt::CheckStateRole).toInt(), static_cast<int>(Qt::Unchecked));
    }

    model.setContentHandler(nullptr);
}

void TestTorrentContentModelFull::testMixedState()
{
    const QVector<TestFile> testFiles = {
        {u"folder1/file1.txt"_s, 1000, BitTorrent::DownloadPriority::Normal},
        {u"folder1/file2.txt"_s, 2000, BitTorrent::DownloadPriority::Ignored}
    };
    auto handler = std::make_unique<FakeTorrentContentHandler>(testFiles);

    TorrentContentModel model;
    model.setContentHandler(handler.get());

    const QModelIndex folder1Index = model.index(0, 0);
    QVERIFY(folder1Index.isValid());

    const QVariant checkState = model.data(folder1Index, Qt::CheckStateRole);
    QCOMPARE(checkState.toInt(), static_cast<int>(Qt::PartiallyChecked));

    const QModelIndex file1Index = model.index(0, 0, folder1Index);
    const QModelIndex file2Index = model.index(1, 0, folder1Index);

    QCOMPARE(model.data(file1Index, Qt::CheckStateRole).toInt(), static_cast<int>(Qt::Checked));
    QCOMPARE(model.data(file2Index, Qt::CheckStateRole).toInt(), static_cast<int>(Qt::Unchecked));

    model.setData(file1Index, Qt::Unchecked, Qt::CheckStateRole);
    QCOMPARE(model.data(folder1Index, Qt::CheckStateRole).toInt(), static_cast<int>(Qt::Unchecked));

    model.setData(file1Index, Qt::Checked, Qt::CheckStateRole);
    model.setData(file2Index, Qt::Checked, Qt::CheckStateRole);
    QCOMPARE(model.data(folder1Index, Qt::CheckStateRole).toInt(), static_cast<int>(Qt::Checked));

    model.setContentHandler(nullptr);
}

void TestTorrentContentModelFull::testNestedFolderPropagation()
{
    const QVector<TestFile> testFiles = {
        {u"level1/level2/level3/deepfile.txt"_s, 5000, BitTorrent::DownloadPriority::Ignored}
    };
    auto handler = std::make_unique<FakeTorrentContentHandler>(testFiles);

    TorrentContentModel model;
    model.setContentHandler(handler.get());

    const QModelIndex level1Index = model.index(0, 0);
    QVERIFY(level1Index.isValid());
    QCOMPARE(model.data(level1Index, Qt::CheckStateRole).toInt(), static_cast<int>(Qt::Unchecked));

    const QModelIndex level2Index = model.index(0, 0, level1Index);
    QVERIFY(level2Index.isValid());

    const QModelIndex level3Index = model.index(0, 0, level2Index);
    QVERIFY(level3Index.isValid());

    const QModelIndex fileIndex = model.index(0, 0, level3Index);
    QVERIFY(fileIndex.isValid());

    model.setData(level1Index, Qt::Checked, Qt::CheckStateRole);

    QCOMPARE(model.data(fileIndex, Qt::CheckStateRole).toInt(), static_cast<int>(Qt::Checked));
    QCOMPARE(model.data(level3Index, Qt::CheckStateRole).toInt(), static_cast<int>(Qt::Checked));
    QCOMPARE(model.data(level2Index, Qt::CheckStateRole).toInt(), static_cast<int>(Qt::Checked));
    QCOMPARE(model.data(level1Index, Qt::CheckStateRole).toInt(), static_cast<int>(Qt::Checked));

    model.setData(level1Index, Qt::Unchecked, Qt::CheckStateRole);

    QCOMPARE(model.data(fileIndex, Qt::CheckStateRole).toInt(), static_cast<int>(Qt::Unchecked));
    QCOMPARE(model.data(level3Index, Qt::CheckStateRole).toInt(), static_cast<int>(Qt::Unchecked));
    QCOMPARE(model.data(level2Index, Qt::CheckStateRole).toInt(), static_cast<int>(Qt::Unchecked));
    QCOMPARE(model.data(level1Index, Qt::CheckStateRole).toInt(), static_cast<int>(Qt::Unchecked));

    model.setContentHandler(nullptr);
}

void TestTorrentContentModelFull::testCheckAll()
{
    const QVector<TestFile> testFiles = {
        {u"file1.txt"_s, 1000, BitTorrent::DownloadPriority::Ignored},
        {u"file2.txt"_s, 2000, BitTorrent::DownloadPriority::Normal},
        {u"folder/file3.txt"_s, 3000, BitTorrent::DownloadPriority::Ignored}
    };
    auto handler = std::make_unique<FakeTorrentContentHandler>(testFiles);

    TorrentContentModel model;
    model.setContentHandler(handler.get());

    for (int i = 0; i < model.rowCount(); ++i)
    {
        const QModelIndex index = model.index(i, 0);
        model.setData(index, Qt::Checked, Qt::CheckStateRole);
    }

    for (int i = 0; i < model.rowCount(); ++i)
    {
        const QModelIndex index = model.index(i, 0);
        const QVariant checkState = model.data(index, Qt::CheckStateRole);

        if (model.itemType(index) == TorrentContentModelItem::FileType)
        {
            QCOMPARE(checkState.toInt(), static_cast<int>(Qt::Checked));
        }
        else
        {
            QVERIFY((checkState.toInt() == static_cast<int>(Qt::Checked))
                    || (checkState.toInt() == static_cast<int>(Qt::PartiallyChecked)));
        }
    }

    model.setContentHandler(nullptr);
}

void TestTorrentContentModelFull::testCheckNone()
{
    const QVector<TestFile> testFiles = {
        {u"file1.txt"_s, 1000, BitTorrent::DownloadPriority::Normal},
        {u"file2.txt"_s, 2000, BitTorrent::DownloadPriority::Ignored},
        {u"folder/file3.txt"_s, 3000, BitTorrent::DownloadPriority::Normal}
    };
    auto handler = std::make_unique<FakeTorrentContentHandler>(testFiles);

    TorrentContentModel model;
    model.setContentHandler(handler.get());

    for (int i = 0; i < model.rowCount(); ++i)
    {
        const QModelIndex index = model.index(i, 0);
        model.setData(index, Qt::Unchecked, Qt::CheckStateRole);
    }

    for (int i = 0; i < model.rowCount(); ++i)
    {
        const QModelIndex index = model.index(i, 0);
        const QVariant checkState = model.data(index, Qt::CheckStateRole);

        if (model.itemType(index) == TorrentContentModelItem::FileType)
        {
            QCOMPARE(checkState.toInt(), static_cast<int>(Qt::Unchecked));
        }
        else
        {
            QVERIFY((checkState.toInt() == static_cast<int>(Qt::Unchecked))
                    || (checkState.toInt() == static_cast<int>(Qt::PartiallyChecked)));
        }
    }

    model.setContentHandler(nullptr);
}

void TestTorrentContentModelFull::testWidgetCheckAll()
{
    const QVector<TestFile> testFiles = {
        {u"file1.txt"_s, 1000, BitTorrent::DownloadPriority::Ignored},
        {u"file2.txt"_s, 2000, BitTorrent::DownloadPriority::Normal},
        {u"folder/file3.txt"_s, 3000, BitTorrent::DownloadPriority::Ignored}
    };
    auto handler = std::make_unique<FakeTorrentContentHandler>(testFiles);

    TorrentContentWidget widget;
    widget.setContentHandler(handler.get());

    widget.checkAll();

    const QAbstractItemModel *model = widget.model();
    QVERIFY(model != nullptr);

    for (int i = 0; i < model->rowCount(); ++i)
    {
        const QModelIndex index = model->index(i, TorrentContentModelItem::COL_NAME);
        const QVariant checkState = model->data(index, Qt::CheckStateRole);

        if (checkState.isValid())
        {
            QVERIFY((checkState.toInt() == static_cast<int>(Qt::Checked))
                    || (checkState.toInt() == static_cast<int>(Qt::PartiallyChecked)));
        }
    }

    widget.setContentHandler(nullptr);
}

void TestTorrentContentModelFull::testWidgetCheckNone()
{
    const QVector<TestFile> testFiles = {
        {u"file1.txt"_s, 1000, BitTorrent::DownloadPriority::Normal},
        {u"file2.txt"_s, 2000, BitTorrent::DownloadPriority::Ignored},
        {u"folder/file3.txt"_s, 3000, BitTorrent::DownloadPriority::Normal}
    };
    auto handler = std::make_unique<FakeTorrentContentHandler>(testFiles);

    TorrentContentWidget widget;
    widget.setContentHandler(handler.get());

    widget.checkNone();

    const QAbstractItemModel *model = widget.model();
    QVERIFY(model != nullptr);

    for (int i = 0; i < model->rowCount(); ++i)
    {
        const QModelIndex index = model->index(i, TorrentContentModelItem::COL_NAME);
        const QVariant checkState = model->data(index, Qt::CheckStateRole);

        if (checkState.isValid())
        {
            QVERIFY((checkState.toInt() == static_cast<int>(Qt::Unchecked))
                    || (checkState.toInt() == static_cast<int>(Qt::PartiallyChecked)));
        }
    }

    widget.setContentHandler(nullptr);
}

void TestTorrentContentModelFull::testWidgetSelectionModel()
{
    const QVector<TestFile> testFiles = {
        {u"file1.txt"_s, 1000, BitTorrent::DownloadPriority::Normal},
        {u"file2.txt"_s, 2000, BitTorrent::DownloadPriority::Normal},
        {u"file3.txt"_s, 3000, BitTorrent::DownloadPriority::Normal}
    };
    auto handler = std::make_unique<FakeTorrentContentHandler>(testFiles);

    TorrentContentWidget widget;
    widget.setContentHandler(handler.get());

    QItemSelectionModel *selectionModel = widget.selectionModel();
    QVERIFY(selectionModel != nullptr);

    const QAbstractItemModel *model = widget.model();
    QVERIFY(model != nullptr);

    QVERIFY(selectionModel->selectedRows().isEmpty());

    const QModelIndex file1Index = model->index(0, TorrentContentModelItem::COL_NAME);
    QVERIFY(file1Index.isValid());

    selectionModel->select(file1Index, QItemSelectionModel::Select | QItemSelectionModel::Rows);

    QCOMPARE(selectionModel->selectedRows().size(), 1);

    const QModelIndexList selected = selectionModel->selectedRows();
    QCOMPARE(selected[0].data().toString(), u"file1.txt"_s);

    const QModelIndex file2Index = model->index(1, TorrentContentModelItem::COL_NAME);
    selectionModel->select(file2Index, QItemSelectionModel::Select | QItemSelectionModel::Rows);

    QCOMPARE(selectionModel->selectedRows().size(), 2);

    selectionModel->clearSelection();
    QVERIFY(selectionModel->selectedRows().isEmpty());

    widget.setContentHandler(nullptr);
}

void TestTorrentContentModelFull::testWidgetFilterPattern()
{
    const QVector<TestFile> testFiles = {
        {u"docs/report.pdf"_s, 1000, BitTorrent::DownloadPriority::Normal},
        {u"docs/manual.txt"_s, 2000, BitTorrent::DownloadPriority::Normal},
        {u"videos/movie.mp4"_s, 3000, BitTorrent::DownloadPriority::Normal},
        {u"readme.txt"_s, 500, BitTorrent::DownloadPriority::Normal}
    };
    auto handler = std::make_unique<FakeTorrentContentHandler>(testFiles);

    TorrentContentWidget widget;
    widget.setContentHandler(handler.get());

    const QAbstractItemModel *model = widget.model();
    QVERIFY(model != nullptr);
    QCOMPARE(model->rowCount(), 3);

    widget.setFilterPattern(u".txt"_s, FilterPatternFormat::PlainText);

    QVERIFY(model->rowCount() >= 1);

    widget.setFilterPattern(QString(), FilterPatternFormat::PlainText);
    QCOMPARE(model->rowCount(), 3);

    widget.setContentHandler(nullptr);
}

void TestTorrentContentModelFull::testPrioritySyncOrder()
{
    const QVector<TestFile> testFiles = {
        {u"a.txt"_s, 100, BitTorrent::DownloadPriority::Normal},
        {u"b.txt"_s, 200, BitTorrent::DownloadPriority::Normal},
        {u"c.txt"_s, 300, BitTorrent::DownloadPriority::Normal},
        {u"d.txt"_s, 400, BitTorrent::DownloadPriority::Normal},
        {u"e.txt"_s, 500, BitTorrent::DownloadPriority::Normal}
    };
    auto handler = std::make_unique<FakeTorrentContentHandler>(testFiles);

    int callbackCount = 0;
    handler->setPrioritiesChangedCallback([&callbackCount]() { ++callbackCount; });

    TorrentContentModel model;
    model.setContentHandler(handler.get());

    callbackCount = 0;

    model.setData(model.index(0, 0), static_cast<int>(BitTorrent::DownloadPriority::Maximum), Qt::EditRole);
    QVERIFY(callbackCount >= 1);

    model.setData(model.index(2, 0), static_cast<int>(BitTorrent::DownloadPriority::High), Qt::EditRole);
    QVERIFY(callbackCount >= 2);

    model.setData(model.index(4, 0), static_cast<int>(BitTorrent::DownloadPriority::Ignored), Qt::EditRole);
    QVERIFY(callbackCount >= 3);

    QList<BitTorrent::DownloadPriority> modelPriorities = model.getFilePriorities();
    QList<BitTorrent::DownloadPriority> handlerPriorities = handler->filePriorities();

    QCOMPARE(modelPriorities.size(), 5);
    QCOMPARE(handlerPriorities.size(), 5);

    QCOMPARE(modelPriorities[0], BitTorrent::DownloadPriority::Maximum);
    QCOMPARE(modelPriorities[1], BitTorrent::DownloadPriority::Normal);
    QCOMPARE(modelPriorities[2], BitTorrent::DownloadPriority::High);
    QCOMPARE(modelPriorities[3], BitTorrent::DownloadPriority::Normal);
    QCOMPARE(modelPriorities[4], BitTorrent::DownloadPriority::Ignored);

    QCOMPARE(modelPriorities, handlerPriorities);

    model.setContentHandler(nullptr);
}

void TestTorrentContentModelFull::testWidgetPrioritySync()
{
    const QVector<TestFile> testFiles = {
        {u"file1.txt"_s, 1000, BitTorrent::DownloadPriority::Normal},
        {u"file2.txt"_s, 2000, BitTorrent::DownloadPriority::Normal},
        {u"file3.txt"_s, 3000, BitTorrent::DownloadPriority::Normal}
    };
    auto handler = std::make_unique<FakeTorrentContentHandler>(testFiles);

    int callbackCount = 0;
    handler->setPrioritiesChangedCallback([&callbackCount]() { ++callbackCount; });

    TorrentContentWidget widget;
    widget.setContentHandler(handler.get());

    QAbstractItemModel *model = widget.model();
    QVERIFY(model != nullptr);

    callbackCount = 0;

    widget.checkNone();
    QVERIFY(callbackCount >= 1);

    QList<BitTorrent::DownloadPriority> priorities = handler->filePriorities();
    for (const auto &p : priorities)
    {
        QCOMPARE(p, BitTorrent::DownloadPriority::Ignored);
    }

    widget.checkAll();

    priorities = handler->filePriorities();
    for (const auto &p : priorities)
    {
        QCOMPARE(p, BitTorrent::DownloadPriority::Normal);
    }

    widget.setContentHandler(nullptr);
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    TestTorrentContentModelFull test;
    return QTest::qExec(&test, argc, argv);
}

#include "testtorrentcontentmodel.moc"
