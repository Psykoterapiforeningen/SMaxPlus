#pragma once

#include "CellModel.h"

#include <QSet>

struct VariableSlider {
    QString name;
    double minimum;
    double maximum;
    double step;
    double value;
    int speed; // steps per second

    bool valid() const;
    double snapped(double position) const;
    QVariantMap toMap() const;
    bool operator==(const VariableSlider &) const = default;
};

struct SliderSettings {
    QList<VariableSlider> items;
    bool autoRecalculate = true;

    bool operator==(const SliderSettings &) const = default;
    int indexOf(const QString &name) const;
    bool configure(VariableSlider slider);
    QString bind(const QString &input) const;
    static QSet<QString> dependentCells(const QVector<NotebookCell> &cells, const QString &name);
};
