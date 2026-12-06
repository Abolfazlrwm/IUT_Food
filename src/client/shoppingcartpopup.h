#ifndef SHOPPINGCARTPOPUP_H
#define SHOPPINGCARTPOPUP_H

#include <QWidget>

class QLabel;
class QPushButton;
class QScrollArea;
class QVBoxLayout;

//! Dropdown basket attached to the cart button of the customer app bar.
//!
//! v2.18: every line is editable in place (− n + and a remove link), the
//! kitchen is named in the header and the subtotal sits next to the
//! checkout button - the old popup was a read-only text list, so a
//! wrong quantity could only be fixed by placing the order anyway.
class ShoppingCartPopup : public QWidget
{
    Q_OBJECT
public:
    explicit ShoppingCartPopup(QWidget *parent = nullptr);
    void updateContent();

signals:
    void checkoutRequested();

private:
    QLabel *m_titleLabel;
    QScrollArea *m_scroll;
    QWidget *m_rows;
    QVBoxLayout *m_rowsLayout;
    QLabel *m_emptyLabel;
    QLabel *m_totalPriceLabel;
    QPushButton *m_checkoutButton;
    QPushButton *m_clearButton;
};

#endif // SHOPPINGCARTPOPUP_H
