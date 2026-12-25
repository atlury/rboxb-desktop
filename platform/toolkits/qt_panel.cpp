#include <QApplication>
#include <QPushButton>
int main(int argc, char **argv) {
    QApplication app(argc,argv);
    if (app.platformName()!="rbd") return 2;
    QPushButton button("Qt   /   Ready");
    button.setAccessibleName("Toggle");
    button.setFixedSize(320,400);
    button.setCheckable(true);
    QObject::connect(&button,&QPushButton::toggled,[&](bool on){
        button.setText(on?"Qt   /   Active":"Qt   /   Ready");
    });
    button.show();
    return app.exec();
}
