#include "core/ProjectViews.h"

#include <QtTest>

namespace {

je::PythonEntity node(const QString& name, const QList<int>& targets = {}) {
    je::PythonEntity entity{name, {name + ".py", 0, 0}, {}, {}};
    for (const int target : targets) {
        entity.dependencies.append({target, {entity.point.path, target + 1, 4}});
    }
    return entity;
}

je::PythonProject sample() {
    je::PythonProject p;
    p.classes = {node("pkg.Root"), node("pkg.Parent", {0}), node("pkg.Child", {1, 3}),
                 node("pkg.Mixin"), node("pkg.Independent"), node("pkg.Grandchild", {2, 0})};
    p.modules = {node("alpha", {1}), node("beta", {0}), node("gamma", {1}), node("delta")};
    for (int i = 0; i < 10; ++i) {
        p.classes[2].members.append({je::PythonMember::Method, QStringLiteral("task%1").arg(i),
                                     {QStringLiteral("pkg.py"), 10 + i, 8}});
    }
    return p;
}

const je::DiagramCard* card(const je::ProjectDiagram& scene, int entity) {
    for (const auto& item : scene.cards) {
        if (item.entity == entity) {
            return &item;
        }
    }
    return nullptr;
}

void verifyGeometry(const je::ProjectDiagram& scene) {
    const QRectF bounds(QPointF(), scene.size);
    for (const auto& current : scene.cards) {
        QVERIFY(bounds.contains(current.rect));
        QVERIFY(!current.rect.isEmpty());
        for (const auto& other : scene.cards) {
            if (other.entity != current.entity) {
                QVERIFY(!current.rect.intersects(other.rect));
            }
        }
    }
    for (const auto& link : scene.links) {
        QVERIFY(link.points.size() >= 2);
        QVERIFY(scene.cards.at(link.from).rect.contains(link.points.first()));
        QVERIFY(scene.cards.at(link.to).rect.contains(link.points.last()));
        QVERIFY(!link.point.path.isEmpty());
        for (int i = 1; i < link.points.size(); ++i) {
            const auto first = link.points.at(i - 1);
            const auto last = link.points.at(i);
            QVERIFY(first != last);
            QVERIFY(first.x() == last.x() || first.y() == last.y());
            QVERIFY(bounds.contains(last));
            const auto line = QRectF(first, last).normalized().adjusted(-0.1, -0.1, 0.1, 0.1);
            for (const auto& box : scene.cards) {
                QVERIFY(!box.rect.adjusted(1, 1, -1, -1).intersects(line));
            }
        }
    }
}

}  // namespace

class TestProjectViews : public QObject {
    Q_OBJECT

private slots:
    void placesParentsBeforeDerivedClassesAndRoutesAroundOthers() {
        const auto scene = je::buildProjectDiagram(sample(), {}, cancel_);
        QCOMPARE(scene.matches.size(), 6);
        QCOMPARE(scene.cards.size(), 6);
        QCOMPARE(scene.links.size(), 5);
        QVERIFY(!scene.limited);
        verifyGeometry(scene);
        for (const auto& link : scene.links) {
            QVERIFY(!link.cycle);
            QVERIFY(scene.cards.at(link.from).rect.left() > scene.cards.at(link.to).rect.right());
        }
    }

    void handlesCyclesInOneColumnWithoutHidingImports() {
        je::DiagramRequest request;
        request.kind = je::DiagramKind::Modules;
        const auto scene = je::buildProjectDiagram(sample(), request, cancel_);
        QCOMPARE(scene.cards.size(), 4);
        QCOMPARE(scene.links.size(), 3);
        verifyGeometry(scene);
        int cyclic = 0;
        for (const auto& link : scene.links) {
            if (link.cycle) {
                ++cyclic;
                QCOMPARE(scene.cards.at(link.from).rect.left(), scene.cards.at(link.to).rect.left());
            }
        }
        QCOMPARE(cyclic, 2);
    }

    void focusShowsDirectNeighboursAndSearchRevealsHiddenMembers() {
        je::DiagramRequest request;
        request.focus = 2;
        const auto related = je::buildProjectDiagram(sample(), request, cancel_);
        QCOMPARE(related.cards.size(), 4);
        QVERIFY(card(related, 1) && card(related, 2) && card(related, 3) && card(related, 5));
        QCOMPARE(related.links.size(), 3);
        request.query = " TaSk9 ";
        const auto match = je::buildProjectDiagram(sample(), request, cancel_);
        QCOMPARE(match.matches, QList<int>{2});
        QCOMPARE(match.cards.size(), 1);
        const auto& view = match.cards.first();
        QVERIFY(view.rows.contains(9));
        QVERIFY(view.rows.size() < 10);
        QCOMPARE(view.rows.size() + view.omitted, 10);
        request.members = false;
        const auto compact = je::buildProjectDiagram(sample(), request, cancel_);
        QVERIFY(compact.cards.first().rows.isEmpty());
        QVERIFY(compact.cards.first().rect.height() < view.rect.height());
    }

    void largeDiagramsRemainSearchableAndCanRevealAnOffscreenSelection() {
        je::PythonProject p;
        for (int i = 0; i < 500; ++i) {
            p.classes.append(node(QStringLiteral("mod.T%1").arg(i)));
        }
        je::DiagramRequest request;
        request.anchor = 499;
        const auto scene = je::buildProjectDiagram(p, request, cancel_);
        QVERIFY(scene.limited);
        QCOMPARE(scene.matches.size(), 500);
        QVERIFY(scene.cards.size() <= 64);
        QVERIFY(card(scene, 499));
        verifyGeometry(scene);
        request.query = "no such class";
        const auto empty = je::buildProjectDiagram(p, request, cancel_);
        QVERIFY(empty.cards.isEmpty());
        QVERIFY(empty.links.isEmpty());
        cancel_ = true;
        QVERIFY(je::buildProjectDiagram(p, request, cancel_).cancelled);
        cancel_ = false;
    }

    void denseAndDisconnectedGraphsStayBounded() {
        je::PythonProject p;
        for (int i = 0; i < 64; ++i) {
            QList<int> refs;
            for (int j = 0; j < 64; ++j) {
                if (j != i && (i * 3 + j) % 11 == 0) {
                    refs.append(j);
                }
            }
            p.classes.append(node(QStringLiteral("m.C%1").arg(i), refs));
        }
        const auto scene = je::buildProjectDiagram(p, {}, cancel_);
        QCOMPARE(scene.cards.size(), 64);
        QVERIFY(scene.limited && scene.links.size() <= 192);
        verifyGeometry(scene);
    }

    void routeFilterMatchesAllWordsAcrossColumnsAndSortsByLocation() {
        je::PythonProject p;
        p.routes = {{je::PythonRoute::Flask, "GET", "/v1/items", "pkg.items", "products", {"app.py", 10, 0}, {}},
                    {je::PythonRoute::FastAPI, "POST", "/v1/users", "pkg.save", "", {"app.py", 2, 0}, {}},
                    {je::PythonRoute::Django, "*", "accounts/", "users.signin", "login", {"urls.py", 2, 1}, {}}};
        je::EndpointFilter filter;
        filter.query = "Get   products /V1";
        QCOMPARE(je::matchingEndpoints(p, filter, cancel_), QList<int>{0});
        filter.query = "users";
        filter.framework = je::PythonRoute::FastAPI;
        QCOMPARE(je::matchingEndpoints(p, filter, cancel_), QList<int>{1});
        filter = {};
        filter.sort = je::EndpointFilter::Source;
        QCOMPARE(je::matchingEndpoints(p, filter, cancel_), QList<int>({1, 0, 2}));
        filter.order = Qt::DescendingOrder;
        QCOMPARE(je::matchingEndpoints(p, filter, cancel_), QList<int>({2, 0, 1}));
    }

private:
    std::atomic_bool cancel_ = false;
};

QTEST_GUILESS_MAIN(TestProjectViews)
#include "test_project_views.moc"
